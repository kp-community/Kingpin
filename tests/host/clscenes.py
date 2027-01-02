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
"""clscenes.py: the client scenes, each a function that writes a scene file for kphost (tests/README.md, "The client
scenes"). The stub game plays a scene's sv lines on the server, the client runs its cl lines; the engine's own server
writes the stream the client reads. Each scene sends well-formed messages only, on the generated content."""

import math
import re
import struct
import sys
import textwrap
from collections.abc import Callable
from dataclasses import dataclass, field, replace
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movecode"))
sys.path.append(str(Path(__file__).resolve().parents[1] / "replay"))
import modfile

from gen import bsp, content

MAP = "gen_rooms"
FRAMES = 250  # host frames (10 ms each) of a scene: 2.5 seconds of game time
ENTER = 10  # a server frame by which the client is in the game (it enters at frame 3)
FIRST = 3  # the first entity number a scene uses (1 is the client, 2 the map's door)
EF_ROTATE, EF_COLOR_SHELL, EF_POWERSCREEN = 1, 0x100, 0x200
EF_ANIM01, EF_ANIM23, EF_ANIM_ALL, EF_ANIM_ALLFAST = 0x400, 0x800, 0x1000, 0x2000
RF_MINLIGHT, RF_FULLBRIGHT, RF_TRANSLUCENT, RF_GLOW = 1, 8, 32, 512
RF_SHELL_RED, RF_SHELL_GREEN, RF_SHELL_BLUE = 1024, 2048, 4096
RF_BEAM = 128
EV_OTHER_TELEPORT = 23  # entity_event_t (game/q_shared.h)
RF2_FLAMESHOOTER, RF2_FLAMETHROWER, RF2_PASSLIGHT = 1, 2048, 32768
PMF_NO_PREDICTION, PMF_CHASECAM = 64, 128
RDF_UNDERWATER = 1
STAT_HEALTH, STAT_AMMO_ICON, STAT_AMMO, STAT_LAYOUTS, STAT_FRAGS, STAT_CASH = 1, 2, 3, 13, 14, 16
PRINT_LOW, PRINT_MEDIUM, PRINT_HIGH, PRINT_CHAT = 0, 1, 2, 3
BOX, TWOBOX, CUBE, BALL, ANIM = (
    "models/gen/box.md2",
    "models/gen/twobox.mdx",
    "models/gen/cube.md2",
    "models/gen/ball.mdx",
    "models/gen/anim.mdx",
)


def quoted(s: str) -> str:
    """a word of a scene line: quoted when it is empty or holds a space, a tab, a #, a double quote (written as \\")
    or a new line (written as \\n); a backslash is refused, since the stub game would read it as one of those"""
    if "\\" in s:
        msg = f"a scene word cannot hold a backslash: {s}"
        raise ValueError(msg)
    s = s.replace('"', '\\"').replace("\n", "\\n")
    return f'"{s}"' if not s or any(c in s for c in " \t#\\") else s


@dataclass
class Scene:
    """a scene file being written: the map, the frames, then its lines. The sv lines are written map by map (a
    changemap starts the next) in the order of their frames, those of one frame in the order they were given."""

    doc: str
    map: str = MAP
    frames: int = FRAMES
    sv_lines: list[tuple[int, int, str]] = field(default_factory=list)  # map, frame, line
    cl_lines: list[str] = field(default_factory=list)
    maps: int = 0  # the changemap lines so far
    # the scene this one repeats on another map: the two plays' logs are the same apart from the map's name and checksum
    like: str = ""
    frame_text: str = ""  # text every frame line of the client-state log must hold
    prints: list[str] = field(default_factory=list)  # lines the client's console output must hold
    never: list[str] = field(default_factory=list)  # text no line of it may hold
    downloaded: dict[str, str] = field(default_factory=dict)  # text files of a pak that arrived by download
    home_files: dict[str, str | bytes] = field(
        default_factory=dict
    )  # files in the home folder's main folder (maps.lst, .frames)
    home_links: dict[str, str] = field(default_factory=dict)  # symbolic links under main: path -> target
    kpnp: bool = False  # played over KPNP (two client slots, deathmatch, sv_kpnp 1, cl_kpnp 1; play.py scene_settings)
    twin: bool = True  # a KPNP scene is also played over protocol 32 and the two logs compared (kpnp.rules)
    settings: tuple[str, ...] = ()  # a KPNP scene's settings that replace or follow the server's (play.py KPNP_SERVER)
    # settings given on the command line after the scene profile, for those read at start (the null renderer's size)
    start_settings: tuple[str, ...] = ()
    # a KPNP scene's protocol 32 accepts (a cinematic, a level KPNP could not declare): the client's netchan datagrams
    # are taken only on those connections (play.py kpnp_problem)
    p32_accepts: int = 0
    # a classic scene the local twin plays over protocol 32 and over KPNP (play.py localtwin): False, with the reason,
    # for one whose two plays differ by design
    localtwin: bool = True
    report_twin: bool = False  # the twin's differences from the log are reported, not failed (its numbers are, always)
    # checks of the play's structured log (last-run.log, which holds the info events kpnp.level and kpnp.closed of both
    # sides: the client's close line starts "ev=kpnp.closed server=", the server's "ev=kpnp.closed conn=... client="):
    log: list[str] = field(default_factory=list)  # regular expressions: each must match a line of the log
    log_never: list[str] = field(default_factory=list)  # ... and none may match
    log_count: dict[str, int] = field(default_factory=dict)  # regular expression -> the number of lines that match it
    once: list[str] = field(default_factory=list)  # console lines that appear exactly once
    last_frame_text: str = ""  # text the last frame line of the client-state log must hold
    state: list[str] = field(default_factory=list)  # texts, each of which some line of the client-state log must hold
    state_never: list[str] = field(default_factory=list)  # text no line of the client-state log may hold
    gap_ticks: int = 0  # the longest run of ticks between two frame lines is this long at least, all in the game
    # regular expression -> the number of the client-state log's lines that match it
    state_count: dict[str, int] = field(default_factory=dict)
    every_frame: bool = False  # the client-state log has a frame line for every server frame from its first on
    # the stat a binding gives (the tick lines' hudstat=<stat>,<value>,<level>; play.py hudstat_problem):
    hudstat_runs: int = -1  # the number of runs of consecutive ticks that hold it (-1: not checked)
    hudstat_end: bool = True  # the last tick holds it (False: it does not)
    hudstat_levels: int = 0  # the number of different levels it shows at least (for a number: different values)
    hudstat_stat: int = 0  # the stat these checks look at

    def sv(self, frame: int, *words: object) -> None:
        self.sv_lines.append((self.maps, frame, " ".join(["sv", str(frame), *(quoted(str(w)) for w in words)])))
        if words[0] == "changemap":
            self.maps += 1

    def cl(self, frame: int, command: str) -> None:
        self.cl_lines.append(f"cl {frame} {command}")

    def server_lines(self) -> list[str]:
        """the sv lines in the order the stub game reads them (by map, then frame): the stub game reads them from
        KP_GAME_SCENE too, when no host runs the scene"""
        return [line for _, _, line in sorted(self.sv_lines, key=lambda t: t[:2])]

    def text(self) -> str:
        head = [f"# {line}" for line in textwrap.wrap(self.doc, 116)]
        lines = [*head, f"map {self.map}", f"frames {self.frames}", *self.server_lines(), *self.cl_lines]
        return "\n".join(lines) + "\n"


SCENES: dict[str, Callable[[], Scene]] = {}


def scene(f: Callable[[], Scene]) -> Callable[[], Scene]:
    SCENES[f.__name__] = f
    return f


def new(f: Callable[[], Scene], frames: int = FRAMES) -> Scene:
    """a scene described by the function's docstring"""
    return Scene(" ".join((f.__doc__ or "").split()), frames=frames)


# ---- entities ----


@scene
def entity_spawn_remove() -> Scene:
    """Entities appear, change model and leave: one spawned with the map (in the baselines), two in the game on other
    models, one removed and spawned again with the same number, one removed for good."""
    s = new(entity_spawn_remove)
    s.sv(0, "spawn", 3, BOX, 160, 96, 0)
    s.sv(10, "spawn", 4, TWOBOX, 200, 160, 0)
    s.sv(12, "spawn", 5, CUBE, 180, 200, 8)
    s.sv(15, "set", 4, "model", BALL)
    s.sv(18, "remove", 3)
    s.sv(20, "spawn", 3, CUBE, 170, 64, 0)
    s.sv(22, "remove", 5)
    return s


@scene
def entity_glide() -> Scene:
    """Entities move and turn a little each server frame, so the client interpolates their origins and angles: one
    slides across the room, one turns on the spot, one does both, one stops halfway and starts again."""
    s = new(entity_glide)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.sv(0, "spawn", 4, TWOBOX, 200, 128, 0)
    s.sv(0, "spawn", 5, ANIM, 220, 200, 0)
    s.sv(0, "spawn", 6, CUBE, 180, 90, 16)
    s.sv(5, "glide", 3, 0, 8, 0, 0, 0, 0, 18)
    s.sv(5, "glide", 4, 0, 0, 0, 0, 15, 0, 20)
    s.sv(5, "glide", 5, -3, -4, 0, 0, -10, 5, 16)
    s.sv(6, "glide", 6, 2, 2, 1, 0, 0, 0, 5)
    s.sv(16, "glide", 6, -2, 2, 0, 0, 30, 0, 6)
    return s


@scene
def entity_frames_skins() -> Scene:
    """Model frames and skins: an MDX steps through its eight frames, an MD2 through its four, and a two-skin MDX
    changes skin."""
    s = new(entity_frames_skins)
    s.sv(0, "spawn", 3, ANIM, 180, 80, 0)
    s.sv(0, "spawn", 4, BOX, 180, 128, 0)
    s.sv(0, "spawn", 5, TWOBOX, 180, 176, 0)
    for f in range(1, 17):
        s.sv(2 + f, "set", 3, "frame", f % 8)
        if f % 2 == 0:
            s.sv(2 + f, "set", 4, "frame", f // 2 % 4)
        if f % 4 == 0:
            s.sv(2 + f, "set", 5, "skin", f // 4 % 2)
    return s


@scene
def entity_effects() -> Scene:
    """Effects the client animates by itself: rotation, the frame cycles (0-1, 2-3, all at 2 Hz and at 10 Hz), and
    a colour shell; one entity gains and loses them in the game."""
    s = new(entity_effects)
    s.sv(0, "spawn", 3, BOX, 170, 60, 0)
    s.sv(0, "set", 3, "effects", EF_ROTATE)
    s.sv(0, "spawn", 4, ANIM, 170, 110, 0)
    s.sv(0, "set", 4, "effects", EF_ANIM01)
    s.sv(0, "spawn", 5, ANIM, 170, 150, 0)
    s.sv(0, "set", 5, "effects", EF_ANIM23)
    s.sv(0, "spawn", 6, ANIM, 210, 80, 0)
    s.sv(0, "set", 6, "effects", EF_ANIM_ALL)
    s.sv(0, "spawn", 7, ANIM, 210, 180, 0)
    s.sv(0, "set", 7, "effects", EF_ANIM_ALLFAST)
    s.sv(5, "spawn", 8, BALL, 230, 128, 0)
    s.sv(8, "set", 8, "effects", EF_COLOR_SHELL | EF_ROTATE)
    s.sv(8, "set", 8, "renderfx", RF_SHELL_GREEN)
    s.sv(18, "set", 8, "effects", 0)
    s.sv(18, "set", 8, "renderfx", 0)
    return s


@scene
def entity_flameshooter() -> Scene:
    """Flame shooters and a flamethrower: one shooter faces a wall a few units away and one stands in the open, so
    the client's trace from the muzzle hits the wall for the first and nothing for the second; one with the
    pass-light flag gets no flame from the client; an entity with the client-side flamethrower effect gets its own."""
    s = new(entity_flameshooter)
    s.sv(0, "spawn", FIRST, BALL, 240, 128, 40)
    s.sv(0, "set", FIRST, "renderfx2", RF2_FLAMESHOOTER)
    s.sv(0, "spawn", FIRST + 1, BALL, 100, 60, 40)
    s.sv(0, "set", FIRST + 1, "renderfx2", RF2_FLAMESHOOTER)
    s.sv(0, "spawn", FIRST + 2, BALL, 180, 60, 40)
    s.sv(0, "set", FIRST + 2, "renderfx2", RF2_FLAMESHOOTER | RF2_PASSLIGHT)
    s.sv(0, "spawn", FIRST + 3, BALL, 120, 200, 40)
    s.sv(0, "set", FIRST + 3, "renderfx2", RF2_FLAMETHROWER)
    return s


@scene
def entity_renderfx() -> Scene:
    """Render flags: translucent, full bright, glowing, minimum light, and the three shell colours alone and
    together; flags change in the game."""
    s = new(entity_renderfx)
    flags = (RF_TRANSLUCENT, RF_FULLBRIGHT, RF_GLOW, RF_MINLIGHT, RF_SHELL_RED, RF_SHELL_BLUE)
    for i, rf in enumerate(flags):
        s.sv(0, "spawn", FIRST + i, BALL, 180 + 20 * (i % 2), 40 + 30 * i, 0)
        s.sv(0, "set", FIRST + i, "renderfx", rf)
        if rf & (RF_SHELL_RED | RF_SHELL_BLUE):
            s.sv(0, "set", FIRST + i, "effects", EF_COLOR_SHELL)
    s.sv(12, "set", FIRST, "renderfx", RF_TRANSLUCENT | RF_FULLBRIGHT)
    s.sv(14, "set", FIRST + 5, "renderfx", RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE)
    s.sv(20, "set", FIRST + 2, "renderfx", 0)
    return s


@scene
def entity_alpha_scale() -> Scene:
    """Kingpin's alpha and scale fields: an entity fades out and in, one grows and shrinks, one does both."""
    s = new(entity_alpha_scale)
    s.sv(0, "spawn", 3, TWOBOX, 180, 70, 0)
    s.sv(0, "spawn", 4, BOX, 180, 128, 0)
    s.sv(0, "spawn", 5, BALL, 200, 190, 0)
    for f in range(1, 11):
        a = abs(5 - f) / 5
        s.sv(4 + f, "set", 3, "alpha", f"{a:.2f}")
        s.sv(4 + f, "set", 4, "scale", f"{0.5 + f / 10:.2f}")
        s.sv(6 + f, "set", 5, "alpha", f"{max(a, 0.2):.2f}")
        s.sv(6 + f, "set", 5, "scale", f"{2 - f / 10:.2f}")
    return s


@scene
def entity_parts() -> Scene:
    """Kingpin's model parts: an entity drawn from three parts, which change model and skin in the game, and a part
    taken away."""
    s = new(entity_parts)
    s.sv(0, "spawn", 3, TWOBOX, 190, 128, 0)
    s.sv(0, "set", 3, "part", 0, TWOBOX, 0)
    s.sv(0, "set", 3, "part", 1, BOX, 0)
    s.sv(6, "set", 3, "part", 2, CUBE, 0)
    s.sv(10, "set", 3, "part", 0, TWOBOX, 1)
    s.sv(14, "set", 3, "part", 1, BALL, 0)
    s.sv(18, "set", 3, "part", 2, CUBE, 0)
    s.sv(18, "spawn", 4, BOX, 190, 60, 0)
    s.sv(18, "set", 4, "part", 0, BOX, 0)
    return s


@scene
def entity_part_lerp() -> Scene:
    """Two animated figures change a model part while they step through their frames and move: the first changes its
    second part's skin, as a damage skin does, then changes it back, and keeps blending from its last frame and
    position over those snapshots; the second changes its second part's model, whose frames may not be the old
    model's, and starts again from its new frame."""
    s = new(entity_part_lerp)
    for n, y in ((FIRST, 96), (FIRST + 1, 160)):
        s.sv(0, "spawn", n, ANIM, 180, y, 0)
        s.sv(0, "set", n, "part", 0, ANIM, 0)
        s.sv(0, "set", n, "part", 1, TWOBOX, 0)
        s.sv(ENTER, "glide", n, 2, 0, 0, 0, 5, 0, 16)
        for f in range(16):
            s.sv(ENTER + f, "set", n, "frame", f % 8)
    s.sv(ENTER + 5, "set", FIRST, "part", 1, TWOBOX, 1)
    s.sv(ENTER + 9, "set", FIRST, "part", 1, TWOBOX, 0)
    s.sv(ENTER + 7, "set", FIRST + 1, "part", 1, BALL, 0)
    return s


@scene
def entity_many() -> Scene:
    """Sixty entities in a grid: thirty with the map (in the baselines), thirty more spawned ten at a time, then all
    sixty move at once, then half leave."""
    s = new(entity_many)
    grid = [(x, y) for x in range(6) for y in range(10)]
    half = len(grid) // 2
    for n, (x, y) in enumerate(grid):
        frame = 0 if n < half else 4 + (n - half) // 10
        s.sv(frame, "spawn", FIRST + n, CUBE, 150 + 16 * x, 40 + 18 * y, 4 * (n % 3))
    for n in range(len(grid)):
        s.sv(10, "glide", FIRST + n, 0, 0, 2, 0, 10, 0, 5)
    for n in range(0, len(grid), 2):
        s.sv(18, "remove", FIRST + n)
    return s


@scene
def entity_baselines() -> Scene:
    """Forty entities spawned with the map, so each starts from its baseline, then each changes one field in turn
    (origin, angles, frame, skin, model): the deltas from the baselines and from the frames before."""
    s = new(entity_baselines)
    for n in range(40):
        s.sv(0, "spawn", FIRST + n, [BOX, TWOBOX, CUBE][n % 3], 150 + 24 * (n % 5), 30 + 24 * (n // 5), 0)
    for n in range(40):
        f = 5 + n // 4
        what = n % 5
        if what == 0:
            s.sv(f, "set", FIRST + n, "origin", 150 + 24 * (n % 5), 34 + 24 * (n // 5), 8)
        elif what == 1:
            s.sv(f, "set", FIRST + n, "angles", 0, 45, 0)
        elif what == 2:  # noqa: PLR2004
            s.sv(f, "set", FIRST + n, "frame", 1)
        elif what == 3:  # noqa: PLR2004
            s.sv(f, "set", FIRST + n, "skin", 1)
        else:
            s.sv(f, "set", FIRST + n, "model", BALL)
    return s


# ---- the map ----


@scene
def map_door() -> Scene:
    """The map's door (its first inline model) slides open, turns and slides back: a brush model the client moves
    and interpolates."""
    s = new(map_door)
    s.sv(5, "glide", 2, 0, 4, 0, 0, 0, 0, 10)
    s.sv(15, "glide", 2, 0, 0, 0, 0, 9, 0, 10)
    s.sv(25, "glide", 2, 0, -4, 0, 0, -9, 0, 10)
    return s


@scene
def map_areaportal() -> Scene:
    """The doorway's area portal closes and opens: the entities in the far room leave the frames while it is closed,
    and the frame's area bits change."""
    s = new(map_areaportal)
    s.sv(0, "spawn", 3, BOX, 384, 128, 0)
    s.sv(0, "spawn", 4, TWOBOX, 160, 128, 0)
    s.sv(0, "portal", 1, "open")
    s.sv(8, "portal", 1, "closed")
    s.sv(14, "set", 3, "frame", 2)
    s.sv(16, "portal", 1, "open")
    s.sv(20, "portal", 1, "closed")
    return s


@scene
def map_change() -> Scene:
    """The server changes map in the game: the client reconnects, loads the second map and its entities, which reuse
    the first map's entity numbers on other models."""
    s = new(map_change, frames=400)
    s.localtwin = False  # protocol 32's reconnect at the change: over KPNP the level comes on the same connection
    s.sv(0, "spawn", 3, BOX, 160, 96, 0)
    s.sv(0, "spawn", 4, TWOBOX, 200, 160, 0)
    s.sv(10, "set", 3, "frame", 1)
    s.sv(14, "changemap", "gen_rooms2")
    s.sv(0, "spawn", 3, BALL, 180, 128, 0)
    s.sv(0, "spawn", 5, CUBE, 200, 90, 0)
    s.sv(12, "glide", 3, 0, 4, 0, 0, 10, 0, 10)
    return s


# ---- configstrings ----


@scene
def cs_lightstyles() -> Scene:
    """Light styles set in the game: the map's style 1 pulses, then style 1 and a new style change their patterns,
    and style 1 goes back to steady."""
    s = new(cs_lightstyles)
    s.sv(0, "cs", "light", 1, "mmnnoopqrstuvwxyzyxwvutsrqponnm")
    s.sv(8, "cs", "light", 1, "az")
    s.sv(10, "cs", "light", 12, "abcdefghijklmnopqrstuvwxyz")
    s.sv(16, "cs", "light", 1, "m")
    s.sv(18, "cs", "light", 12, "")
    return s


@scene
def cs_names_models() -> Scene:
    """Configstrings set in the game: the level's name, general strings set, changed and cleared, and a model and a
    picture registered after the map has loaded."""
    s = new(cs_names_models)
    s.sv(0, "cs", "name", 0, "generated rooms")
    s.sv(6, "cs", "general", 0, "first general string")
    s.sv(7, "cs", "general", 5, "another one")
    s.sv(9, "model", ANIM)
    s.sv(9, "image", "/pics/gen_panel.tga")
    s.sv(11, "cs", "general", 0, "changed")
    s.sv(12, "spawn", 3, ANIM, 180, 128, 0)
    s.sv(15, "cs", "general", 5, "")
    s.sv(16, "cs", "name", 0, "renamed")
    return s


@scene
def cs_fog_sky_statusbar() -> Scene:
    """The map's fog (density and colour) and sky set as it loads, and the status bar's program replaced in the
    game."""
    s = new(cs_fog_sky_statusbar)
    s.sv(0, "cs", "density", 0, "0.002")
    s.sv(0, "cs", "fogval", 0, "0.4 0.5 0.6")
    s.sv(0, "cs", "sky", 0, "gen2")
    s.sv(10, "cs", "statusbar", 0, "xv 0 yb -24 string scene xl 8 yt 40 num 3 1")
    s.sv(12, "ps", "stat", STAT_HEALTH, 42)
    s.sv(18, "cs", "statusbar", 0, "xl 8 yt 64 picn /pics/gen_icon.tga")
    return s


@scene
def cs_sky_in_game() -> Scene:
    """The sky set to a name with ".." that stays inside the game folders ("../textures/sky/gen2" is
    textures/sky/gen2): the client keeps it."""
    s = new(cs_sky_in_game)
    s.sv(0, "cs", "sky", 0, "../textures/sky/gen2")
    return s


@scene
def cs_sky_outside_game() -> Scene:
    """The sky set to a name with ".." that climbs out of the game folders ("../../outside"): the client refuses it
    and holds no sky."""
    s = new(cs_sky_outside_game)
    s.sv(0, "cs", "sky", 0, "../../outside")
    return s


# ---- what the server tells the player ----


@scene
def print_levels() -> Scene:
    """Prints of each level to everyone, prints to the player, and centre prints of one and of three lines."""
    s = new(print_levels)
    s.sv(ENTER, "print", PRINT_LOW, "a low print")
    s.sv(ENTER + 1, "print", PRINT_MEDIUM, "a medium print")
    s.sv(ENTER + 2, "print", PRINT_HIGH, "a high print")
    s.sv(ENTER + 3, "print", PRINT_CHAT, "someone: a chat line")
    s.sv(ENTER + 4, "cprint", "a print to the player alone")
    s.sv(ENTER + 5, "center", "one line in the centre")
    s.sv(ENTER + 9, "center", "three lines\nin the centre\nof the screen")
    return s


@scene
def stuff_refused() -> Scene:
    """The server sends the client an unbind, two cvars only the player may set, a setenv, two sets with a flag (of a
    write-protected cvar and of a new one), an rcon, and a say of the player's rcon password: the client refuses them
    all and says what it refused. The cvars keep their values, the new one is not made, and the password is not sent.
    A say of another of the player's cvars sends its value."""
    s = new(stuff_refused)
    stuff_refused_lines(s, (150, 155, 160))
    return s


def stuff_refused_lines(s: Scene, asks: tuple[int, int, int]) -> None:
    """stuff_refused's lines and checks; asks: the frames at which the player reads basedir, gamedir and stuffedinfo"""
    s.cl(20, "set rcon_password kpsecret")
    s.cl(21, "set kpshared visible")
    s.sv(ENTER, "stuff", "unbind f\n")
    s.sv(ENTER + 2, "stuff", "set gl_driver none\nset basedir elsewhere\n")
    s.sv(ENTER + 3, "stuff", "setenv KP_STUFFED 1\n")
    s.sv(ENTER + 4, "stuff", "set gamedir elsewhere u\nset stuffedinfo 1 u\n")
    s.sv(ENTER + 5, "stuff", "rcon status\ncmd say $rcon_password\ncmd say shared $kpshared\n")
    for frame, cvar in zip(asks, ("basedir", "gamedir", "stuffedinfo"), strict=True):
        s.cl(frame, cvar)
    s.prints += [
        "unbind can only be used locally: unbind f",
        "gl_driver can only be used locally: set gl_driver none",
        "basedir can only be used locally: set basedir elsewhere",
        "setenv can only be used locally: setenv KP_STUFFED 1",
        "set with a flag can only be used locally: set gamedir elsewhere u",
        "set with a flag can only be used locally: set stuffedinfo 1 u",
        "rcon can only be used locally: rcon status",
        "rcon_password can only be used locally: cmd say $rcon_password",
        "unnamed: shared visible",
    ]
    s.never += ['"basedir" is "elsewhere"', '"gamedir" is "elsewhere"', '"stuffedinfo" is "1"', "kpsecret"]


@scene
def stuff_bind() -> Scene:
    """The server sends the client two binds, a bind of a command only the player may use, and an unbindall. The
    client takes the binds and marks them as the server's, shown by bindlist, and refuses the unbindall. The key's
    command runs as server text: the one of a server's bind is refused by name, a player's own bind of the same key
    is not."""
    s = new(stuff_bind)
    s.sv(ENTER, "stuff", "bind 9 use harpoon\nbind k set gl_driver none\nbind j set gl_driver none\n")
    # a config sent as it is in a file: a comment after the value is not part of the bind
    s.sv(ENTER, "stuff", "bind f2 radio            // turns radio power on/off\nbind z scope   // a comment\n")
    s.sv(ENTER, "stuff", "unbindall\n")
    s.cl(150, "host_key 9")
    s.cl(160, "host_key k")
    s.cl(170, "bind j set gl_driver opengl32")
    s.cl(180, "host_key j")
    s.cl(190, "bindlist")
    s.prints += [
        'Server bound 9 to "use harpoon"',
        'Server bound k to "set gl_driver none"',
        'Server bound F2 to "radio"',
        'Server bound z to "scope"',
        "unbindall can only be used locally: unbindall",
        "gl_driver can only be used locally: set gl_driver none",
        '9 "use harpoon" (server)',
        'j "set gl_driver opengl32"',
    ]
    s.never.append("locally: set gl_driver opengl32")
    return s


@scene
def stuff_bind_restore() -> Scene:
    """The player binds three keys, then the server binds the first two and a fourth, and the player binds the
    second again (that bind replaces the server's). The server then disconnects the player and, after that, binds the
    third key, which is refused: the player is no longer on that server. After leaving, the keys have the player's own
    bindings: the first its own again, the second the player's later bind, the third untouched and the fourth none."""
    s = new(stuff_bind_restore)
    s.cl(1, "bind 8 +attack")
    s.cl(1, "bind 7 +moveup")
    s.cl(1, "bind 5 +movedown")
    s.sv(ENTER, "stuff", "bind 8 use harpoon\nbind 7 use fist\nbind 6 use bat\n")
    s.cl(150, "bind 7 +moveright")
    s.cl(160, "bindlist")
    s.sv(20, "stuff", "disconnect\nbind 5 use crowbar\n")
    s.cl(240, "bind 8")
    s.cl(240, "bind 7")
    s.cl(240, "bind 6")
    s.cl(240, "bind 5")
    s.prints += [
        '6 "use bat" (server)',
        '7 "+moveright"',
        '8 "use harpoon" (server)',
        '"8" = "+attack"',
        '"7" = "+moveright"',
        '"6" is not bound',
        '"5" = "+movedown"',
    ]
    return s


@scene
def exec_downloaded() -> Scene:
    """The client execs a config file of a downloaded pak, as a mod's server asks for its client files. The file runs
    as the server's text: its set of an ordinary cvar works, its bind is a server bind and its set of a cvar only the
    player may set is refused."""
    s = new(exec_downloaded)
    s.downloaded["modconfig"] = 'set testver 1\nbind 9 "use harpoon"\nset gl_driver x\n'
    s.cl(150, "exec modconfig")
    s.cl(160, "testver")
    s.prints += [
        '"testver" is "1"',
        'Server bound 9 to "use harpoon"',
        "gl_driver can only be used locally: set gl_driver x",
    ]
    return s


@scene
def exec_server_files() -> Scene:
    """The client execs files a server could have sent: a player model's extras.txt in a downloaded pak (a file of a
    type the game downloads, not a config file) and a loose skinfolder.txt (a type the game downloads as a file), the
    same type named with "./" in front, and the files a download leaves beside the file it writes: the file while it
    arrives (.tmp), a pak waiting for the next start (.new) and a file a redownload moved aside (.bak2). All run as the
    server's text: their set of an ordinary cvar works and their set of a cvar only the player may set is refused. The
    player's own .cfg still runs as the player's text."""
    s = new(exec_server_files)
    s.downloaded["players/gen/extras.txt"] = "set inpak 1\nset gl_driver a\n"
    s.home_files["players/gen/skinfolder.txt"] = "set loose 1\nset gl_driver b\n"
    s.home_files["players/gen2/skinfolder.txt"] = "set gl_driver c\n"
    s.home_files["players/gen/extras.tmp"] = "set gl_driver d\n"
    s.home_files["gen.pak.new"] = "set gl_driver e\n"
    s.home_files["maps/gen.bsp.bak2"] = "set gl_driver f\n"
    s.home_files["mine.cfg"] = "set gl_driver mine\n"
    s.cl(150, "exec players/gen/extras.txt")
    s.cl(151, "exec players/gen/skinfolder.txt")
    s.cl(152, "exec ./players/gen2/skinfolder.txt")
    s.cl(153, "exec players/gen/extras.tmp")
    s.cl(154, "exec gen.pak.new")
    s.cl(155, "exec maps/gen.bsp.bak2")
    s.cl(156, "exec mine.cfg")
    s.cl(160, "inpak")
    s.cl(161, "loose")
    s.cl(162, "gl_driver")
    s.prints += [
        '"inpak" is "1"',
        '"loose" is "1"',
        *(f"gl_driver can only be used locally: set gl_driver {v}" for v in "abcdef"),
        '"gl_driver" is "mine"',
    ]
    return s


@scene
def stuff_game_change() -> Scene:
    """The server sends the client the text a server sends to load a new PAK file: an echo, disconnect, a game
    change and reconnect. The game change reloads the binds of main's config.cfg as the player's commands, so none
    is refused, and the player's own commands after it are the player's too."""
    s = new(stuff_game_change)
    s.cl(50, "bind j +moveup")
    s.sv(ENTER, "stuff", "echo Reconnecting to load the new PAK file...\ndisconnect\ngame -\nreconnect\n")
    s.cl(200, "bind k kill")
    s.cl(210, "bindlist")
    s.prints += ["Reloaded binds", 'j "+moveup"', 'k "kill"']
    s.never.append("can only be used locally")
    return s


@scene
def chat() -> Scene:
    """The client says two lines and sends an unknown command; the server sends the chat back to everyone and the
    unknown command's answer to the client."""
    s = new(chat)
    s.cl(120, "say first line of the scene")
    s.cl(150, "say_team second line")
    s.cl(180, "nosuchcommand one two")
    return s


@scene
def layout_inventory() -> Scene:
    """The layout (shown while stat 13 is set) is sent, changed and hidden; the inventory is sent with three items,
    then changed."""
    s = new(layout_inventory)
    s.sv(ENTER, "ps", "stat", STAT_LAYOUTS, 1)
    s.sv(ENTER, "layout", "xv 32 yv 16 string scene xv 32 yv 32 picn /pics/gen_icon.tga")
    s.sv(ENTER + 2, "inventory", 1, 5, 7, 1, 40, 250)
    s.sv(ENTER + 5, "layout", "xv 64 yv 48 string changed")
    s.sv(ENTER + 7, "inventory", 1, 4, 40, 249, 41, 3)
    s.sv(ENTER + 10, "ps", "stat", STAT_LAYOUTS, 0)
    return s


@scene
def layout_bad_index() -> Scene:
    """A layout gives six index words out of range: leader, client and ctf name client 300, and anum and each of the two
    words of stat_string in turn name stat 19, which holds -1. Nothing is drawn for a bad index (anum still draws its
    count), and the string after each is drawn; the client stays in the game and prints what the server sends after the
    layout."""
    s = new(layout_bad_index)
    s.sv(ENTER, "ps", "stat", 19, -1)  # no other part of the client reads stat 19
    s.sv(
        ENTER,
        "layout",
        "xv 0 yv 0 leader 300 xv 0 yv 8 string after_leader "
        "client 0 16 0 300 0 0 0 xv 0 yv 24 string after_client "
        "ctf 0 32 300 0 0 xv 0 yv 40 string after_ctf "
        "anum 19 xv 0 yv 48 string after_anum "
        "stat_string 19 17 xv 0 yv 56 string after_stat_string_configstring "
        "stat_string 17 19 xv 0 yv 64 string after_stat_string_picture",
    )
    s.sv(ENTER + 1, "ps", "stat", STAT_LAYOUTS, 1)
    s.sv(ENTER + 10, "ps", "stat", STAT_LAYOUTS, 0)
    s.sv(ENTER + 12, "print", PRINT_HIGH, "after the layout")
    s.prints.append("after the layout")
    s.never.append("ERROR:")
    return s


@scene
def datagram_room() -> Scene:
    """Unreliable messages beside large frames. 100 entities glide and turn for ten frames from the entry, which makes
    each of those frames large. In every frame from the entry the game sends the player three unreliable messages: a
    layout of about 1,000 bytes, a print and an explosion. While the entities move there is no room for the layout, so
    it is left out, and the print and the explosion are still sent. After they stop there is room for the layout,
    except in the frame that also carries a reliable burst of about 420 bytes. Checks: the client has every frame and
    every print, no layout from the moving frames and every later one but the burst frame's, and the server's close
    line counts units left out."""
    s = new(datagram_room, frames=400)
    s.localtwin = False  # protocol 32's room beside a frame: a KPNP connection sends what the frame leaves out
    count, glide, last = 100, 10, ENTER + 25
    for i in range(count):
        s.sv(0, "spawn", FIRST + i, BOX, 90 + 12 * (i % 10), 50 + 14 * (i // 10), 0)
        sign = 1 if i % 2 else -1
        # a glide moves from the frame after its line: these move in the frames ENTER to ENTER + glide - 1
        s.sv(ENTER - 1, "glide", FIRST + i, 0.5 * sign, 0.25 * -sign, 0, 0, 4 * sign, 0, glide)
    for f in range(ENTER, last + 1):
        tag = "g" if f < ENTER + glide else "a"
        s.sv(f, "layout_u", f"xv 0 yv 0 string {tag}{f} " + "xv 0 yv 0 string x " * 52)
        s.sv(f, "cprint_u", f"unreliable {f}\n")
        s.sv(f, "tent", "unicast", 160, 100, 40)
    s.sv(ENTER + 18, "flood", 1, 4, "r" * 100)
    s.prints += [f"unreliable {f}" for f in range(ENTER, last + 1)]
    s.state_count[r'^layout "xv 0 yv 0 string g'] = 0
    s.state_count[r'^layout "xv 0 yv 0 string a'] = last - ENTER - glide  # all but the reliable burst's frame
    s.every_frame = True
    s.log += [r"ev=client\.closed protocol=32 .* units_left_out=[1-9]"]
    return s


def layout_1080(f: Callable[[], Scene], hudsize: int) -> Scene:
    """the scene the two 1920x1080 scenes share: at the given hudsize, a layout (two strings placed by xv and yv, and a
    dt line) and the inventory are shown for some frames"""
    s = new(f)
    s.start_settings = ("null_width 1920", "null_height 1080", f"hudsize {hudsize}")
    s.sv(ENTER, "layout", "xv 32 yv 16 string scene xv 32 yv 32 string2 second xv 0 yv 64 dt 999 0 dtline")
    s.sv(ENTER, "inventory", 1, 5, 7, 1, 40, 250)
    s.sv(ENTER + 1, "ps", "stat", STAT_LAYOUTS, 3)
    s.sv(ENTER + 8, "ps", "stat", STAT_LAYOUTS, 1)
    s.sv(ENTER + 12, "ps", "stat", STAT_LAYOUTS, 0)
    return s


@scene
def layout_classic_1080() -> Scene:
    """At 1920x1080 with hudsize -1 (classic), the layout is drawn at the default HUD size's scale, 1080 / 840 (about
    1.286), and placed in that scale's virtual screen of 1493x840 (xv counts from its centre); the inventory is drawn at
    1080 / 600 (1.8), the community patch's size. The status bar is drawn as in the original game, at scale 1. In the
    null renderer's 2D section the scale is set before each panel and set back to 1 after it."""
    return layout_1080(layout_classic_1080, -1)


@scene
def layout_hud_1080() -> Scene:
    """At 1920x1080 with hudsize 5, the default, the layout is drawn at the HUD's own scale (1080 / 840), with the
    status bar, and the inventory at 1080 / 600, as at any hudsize."""
    return layout_1080(layout_hud_1080, 5)


# ---- the player's state ----


@scene
def player_view() -> Scene:
    """The view: the field of view widens and narrows, kick angles, a screen blend fades in and out, and the
    underwater flag."""
    s = new(player_view)
    s.sv(ENTER, "spawn", 3, TWOBOX, 200, 128, 0)
    for i, fov in enumerate((100, 110, 120, 90, 60, 90)):
        s.sv(ENTER + i, "ps", "fov", fov)
    s.sv(ENTER + 2, "ps", "kick", -4, 2, 0)
    s.sv(ENTER + 3, "ps", "kick", 0, 0, 0)
    for i, a in enumerate((0.2, 0.4, 0.2, 0)):
        s.sv(ENTER + 4 + i, "ps", "blend", 0.8, 0.1, 0.1, a)
    s.sv(ENTER + 9, "ps", "rdflags", RDF_UNDERWATER)
    s.sv(ENTER + 12, "ps", "rdflags", 0)
    return s


@scene
def player_gun() -> Scene:
    """The view weapon: a gun model is given, steps through its frames, moves (offset and angles), is changed for
    another model and taken away."""
    s = new(player_gun)
    s.sv(ENTER, "ps", "gun", BOX)
    for f in range(4):
        s.sv(ENTER + 1 + f, "ps", "gunframe", f)
    s.sv(ENTER + 5, "ps", "gunoffset", 2, -1, 1)
    s.sv(ENTER + 6, "ps", "gunangles", 3, -2, 0)
    s.sv(ENTER + 8, "ps", "gun", ANIM)
    s.sv(ENTER + 8, "ps", "gunframe", 5)
    s.sv(ENTER + 12, "ps", "gun", "")
    return s


@scene
def player_stats() -> Scene:
    """Stats the status bar draws: health down past the point where it blinks, ammunition with its icon, cash and
    frags."""
    s = new(player_stats)
    s.sv(ENTER, "image", "/pics/gen_icon.tga")
    for i in range(10):
        s.sv(ENTER + i, "ps", "stat", STAT_HEALTH, 100 - 10 * i)
        s.sv(ENTER + i, "ps", "stat", STAT_AMMO, 50 - 3 * i)
        s.sv(ENTER + i, "ps", "stat", STAT_CASH, 25 * i)
    s.sv(ENTER + 1, "ps", "stat", STAT_AMMO_ICON, 1)
    s.sv(ENTER + 4, "ps", "stat", STAT_FRAGS, 3)
    return s


@scene
def player_walk() -> Scene:
    """The player walks on the floor with gravity: forward, then to the side, then both, then stops; the client
    predicts each move and the server's frames confirm it."""
    s = new(player_walk)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 64, 128, 40)
    s.cl(140, "+forward")
    s.cl(170, "-forward")
    s.cl(175, "+moveright")
    s.cl(195, "+forward")
    s.cl(215, "-moveright")
    s.cl(225, "-forward")
    return s


@scene
def player_walk_async() -> Scene:
    """The player walks as in player_walk with cl_async on and commands sent every 25 ms, so the frames between two
    commands predict the pending command."""
    s = new(player_walk_async)
    s.cl(1, "set cl_async 1")
    s.cl(1, "set cl_maxfps 40")
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 64, 128, 40)
    s.cl(140, "+forward")
    s.cl(170, "-forward")
    s.cl(175, "+moveright")
    s.cl(195, "+forward")
    s.cl(215, "-moveright")
    s.cl(225, "-forward")
    return s


@scene
def player_chasecam() -> Scene:
    """The player, with the chase camera on, starts with its back to a wall, walks away from it and backs into it
    again: the view is behind and above the player, and the wall holds the camera back at the start and the end."""
    s = new(player_chasecam)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 40, 128, 40)
    s.sv(ENTER, "ps", "pm_flags", PMF_CHASECAM)
    s.cl(140, "+forward")
    s.cl(180, "-forward")
    s.cl(185, "+back")
    s.cl(245, "-back")
    return s


# ---- the QBSP maps (replay/gen/content.py: gen_rooms_q, gen_deep, gen_areas) ----

MAP_QBSP = "gen_rooms_q"  # gen_rooms in the QBSP map layout
MAP_DEEP = "gen_deep"  # gen_rooms' room cut by 131,072 parallel planes: a node tree 131,078 deep
MAP_AREAS_I = "gen_areas_i"  # 300 rooms of 13 units in the IBSP layout: 301 areas, 38 bytes of area bits
MAP_AREAS = "gen_areas"  # 3,000 rooms in a row: room k spans x k to k + 1 and is area k + 1 (3,001 areas)


def room_x(k: int, step: int = 1) -> float:
    """the middle of room k of a many_areas map whose rooms are `step` units long (gen_areas: 1; the map's own player
    start is in room 64)"""
    return k * step + step / 2


def on_qbsp_rooms(original: Callable[[], Scene]) -> Callable[[], Scene]:
    """the scene `original` played on gen_rooms_q: the same lines, a hash file of its own"""

    def twin() -> Scene:
        s = original()
        s.doc = f"On gen_rooms_q, the QBSP layout of gen_rooms, the scene {original.__name__}: {s.doc}"
        s.map = MAP_QBSP
        s.like = original.__name__
        return s

    twin.__name__ = original.__name__ + "_q"
    return twin


scene(on_qbsp_rooms(map_areaportal))
scene(on_qbsp_rooms(player_walk))


def along_the_map(s: Scene, start: tuple[float, float, float]) -> None:
    """the player walks on the floor from `start`, forward, then to the side"""
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", *start)
    s.cl(140, "+forward")
    s.cl(190, "-forward")
    s.cl(195, "+moveright")
    s.cl(225, "-moveright")
    s.cl(240, "host_state")
    s.prints.append("host_state client 4 server 2")


@scene
def qbsp_deep_walk() -> Scene:
    """The player walks along and across gen_deep, the room cut into 131,072 slabs by parallel planes (a node tree
    131,078 deep), while a box glides along it: the server's traces and entity links, the client's prediction and the
    frames all go down the chain, and the client is still in the game at the end."""
    s = new(qbsp_deep_walk)
    s.map = MAP_DEEP
    s.sv(0, "spawn", 3, BOX, 64, 128, 0)
    s.sv(5, "glide", 3, 2, 0, 0, 0, 0, 0, 60)
    along_the_map(s, (200, 128, 40))
    return s


@scene
def qbsp_areas_walk() -> Scene:
    """The player starts in room 1 of gen_areas (3,000 rooms in a row, 3,001 areas, so the whole run of area bits is
    376 bytes) and walks forward through the rooms, from area 2 on, while the area portal between rooms 0 and 1 opens
    and closes and shows and hides the box behind it. Each frame carries the 255 bytes a protocol 32 frame holds, the
    client reads them, the renderer is given the same length, and the client is not dropped."""
    s = new(qbsp_areas_walk)
    s.localtwin = False  # a frame carries 255 bytes of area bits over protocol 32, 376 over KPNP
    s.map = MAP_AREAS
    s.sv(0, "spawn", 3, BOX, room_x(1), 128, 0)
    s.sv(0, "spawn", 4, TWOBOX, room_x(0), 128, 0)
    s.sv(0, "portal", 1, "open")
    s.sv(12, "portal", 1, "closed")
    s.sv(16, "portal", 1, "open")
    along_the_map(s, (room_x(1), 128, 40))
    s.frame_text = " areabytes=255"
    return s


@scene
def qbsp_areas_ibsp_walk() -> Scene:
    """The player starts in room 1 of gen_areas_i (300 rooms of 13 units in the IBSP layout, 301 areas, 38 bytes of area
    bits: more than the original game's 32) and walks forward through the rooms while the area portal between rooms 0
    and 1 opens and closes and shows and hides the box behind it. The client reads the 38 bytes and is not dropped."""
    s = new(qbsp_areas_ibsp_walk)
    s.map = MAP_AREAS_I
    s.sv(0, "spawn", 3, BOX, room_x(1, 13), 128, 0)
    s.sv(0, "spawn", 4, TWOBOX, room_x(0, 13), 128, 0)
    s.sv(0, "portal", 1, "open")
    s.sv(12, "portal", 1, "closed")
    s.sv(16, "portal", 1, "open")
    along_the_map(s, (room_x(1, 13), 128, 40))
    s.frame_text = " areabytes=38"
    return s


@scene
def player_jump_crouch() -> Scene:
    """The player jumps, lands, crouches and stands, then jumps while walking: the view height changes the client
    predicts."""
    s = new(player_jump_crouch)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 64, 128, 40)
    s.cl(140, "+moveup")
    s.cl(150, "-moveup")
    s.cl(190, "+movedown")
    s.cl(215, "-movedown")
    s.cl(225, "+forward")
    s.cl(228, "+moveup")
    s.cl(240, "-moveup")
    s.cl(245, "-forward")
    return s


@scene
def player_turn() -> Scene:
    """The player turns left and right and looks up and down with the keys, standing still: the view angles the
    client sends and predicts."""
    s = new(player_turn)
    s.sv(ENTER, "spawn", 3, TWOBOX, 200, 128, 0)
    s.cl(130, "+left")
    s.cl(150, "-left")
    s.cl(155, "+right")
    s.cl(195, "-right")
    s.cl(200, "+lookup")
    s.cl(215, "-lookup")
    s.cl(220, "+lookdown")
    s.cl(240, "-lookdown")
    return s


@scene
def stuff_crash_refused() -> Scene:
    """The server sends the client the crash command, which only the player may use (the crash tests' command): it is
    refused as server text, with the message the other player-only commands get, and the client goes on."""
    s = new(stuff_crash_refused)
    s.sv(ENTER, "stuff", "crash" + chr(10))
    s.cl(150, "echo still here")
    s.prints += ["crash can only be used locally: crash", "still here "]
    return s


# the diagnostics server text may not run (#473), each as the server sends it; the renderer's names are not registered
# in the host (its renderer is the null one) and are refused by name all the same
DIAGNOSTICS = (
    "r_crashtest null",
    "r_bugreport",
    "set r_shot stuffed",
    "r_framecap 1",
    "set r_sample 1",
    "r_frametrace 1",
    "r_lagdump",
    "set cl_lagtrace 100",
    "cl_lagdump",
    "gl_selftest",
    "set log_private 0",
    "log_level debug",
    "set log_flush 1",
    "log_keep error",
    "set log_stats 1",
)
# the engine's own cvars among them, with their values before and after the server's lines
DIAGNOSTIC_CVARS = {
    "log_private": ("1", "0"),
    "log_level": ("info", "debug"),
    "log_flush": ("0", "1"),
    "log_keep": ("debug", "error"),
    "cl_lagtrace": ("0", "100"),
    "log_stats": ("0", "1"),
}


@scene
def stuff_diagnostics_refused() -> Scene:
    """The server sends the client the diagnostics that end the game or write report folders, screenshots and logs:
    commands, with an argument where they take one, and cvars set with set or by name. The client refuses each one by
    name, the engine's own cvars keep their values, and the client goes on."""
    s = new(stuff_diagnostics_refused)
    s.sv(ENTER, "stuff", "".join(line + "\n" for line in DIAGNOSTICS))
    for i, name in enumerate(DIAGNOSTIC_CVARS):
        s.cl(150 + i, name)
    s.cl(160, "echo still here")
    for line in DIAGNOSTICS:
        words = line.split()
        s.prints.append(f"{words[1] if words[0] == 'set' else words[0]} can only be used locally: {line}")
    s.prints += [f'"{name}" is "{kept}"' for name, (kept, _) in DIAGNOSTIC_CVARS.items()]
    s.prints.append("still here ")
    s.never += [f'"{name}" is "{changed}"' for name, (_, changed) in DIAGNOSTIC_CVARS.items()]
    return s


@scene
def stuff_alias_loop() -> Scene:
    """The server has the client run a config from a downloaded pak, which defines an alias that prints a line and calls
    itself, and then run the alias. Server text may run an alias 16 times in one pass of the command buffer; the client
    then prints ALIAS_LOOP_COUNT and goes on. The structured log shows the 16 runs as one print line and a log.repeats
    line of 15. The alias is defined in a file because a scene's words cannot hold the double quotes of its body."""
    s = new(stuff_alias_loop)
    s.downloaded["kploop.cfg"] = 'alias kploop "echo looped ; kploop"\n'
    s.sv(ENTER, "stuff", "exec kploop.cfg\nkploop\n")
    s.cl(150, "echo still here")
    s.prints += ["looped ", "ALIAS_LOOP_COUNT", "still here "]
    s.log_count[r'ev=print msg="looped '] = 1
    s.log_count[r"ev=log\.repeats repeats=15$"] = 1
    return s


def kpnp_refused_lines(s: Scene, held: str) -> None:
    """the server sends the client `set cl_kpnp 7` and `cl_kpnp 7` (7: a value no scene's client starts with): the
    client refuses both by name and cl_kpnp keeps held, the value the play started with"""
    s.sv(ENTER, "stuff", "set cl_kpnp 7\n")
    s.sv(ENTER + 2, "stuff", "cl_kpnp 7\n")
    s.cl(150, "cl_kpnp")
    s.prints += [
        "cl_kpnp can only be used locally: set cl_kpnp 7",
        "cl_kpnp can only be used locally: cl_kpnp 7",
        f'"cl_kpnp" is "{held}"',
    ]
    s.never.append('"cl_kpnp" is "7"')


@scene
def stuff_kpnp_refused() -> Scene:
    """The server sends the client `set cl_kpnp 7` and `cl_kpnp 7`: the client refuses both by name, as it refuses the
    other settings only the player may change, and cl_kpnp keeps its value (0: a scene's client offers protocol 32 only,
    unless the scene says otherwise). A server's text cannot change the protocol the player offers."""
    s = new(stuff_kpnp_refused)
    kpnp_refused_lines(s, "0")
    return s


# ---- input and the console (host_key, host_char and the host_con... commands: host/client.c) ----


def con(s: Scene, frame: int, *lines: str) -> None:
    """console commands on consecutive frames from FRAME"""
    for i, line in enumerate(lines):
        s.cl(frame + i, line)


@scene
def console_editing() -> Scene:
    """The console line is typed and edited: text typed, the cursor moved by character, to the start and the end and
    by word (Ctrl), characters inserted, deleted (Delete, Backspace, Ctrl+H) and the line sent with Enter."""
    s = new(console_editing, frames=150)
    con(
        s,
        120,
        "toggleconsole",
        "host_keydest",
        'host_char "echo abd"',
        "host_conline",
        "host_key l_arrow",
        "host_char c",
        "host_conline",
        "host_key home",
        "host_conline",
        "host_key del",
        "host_conline",
        "host_key end b_space",
        "host_conline",
        "host_key ctrl+l_arrow",
        "host_conline",
        "host_key ctrl+r_arrow",
        "host_conline",
        "host_key ctrl+h",
        "host_conline",
        "host_key home",
        "host_char e",
        "host_conline",
        "host_key enter",
        "host_conline",
    )
    s.prints += [
        "host_keydest console",
        "host_conline [echo abd] 8",
        "host_conline [echo abcd] 8",
        "host_conline [echo abcd] 0",
        "host_conline [cho abcd] 0",
        "host_conline [cho abc] 7",
        "host_conline [cho abc] 4",
        "host_conline [cho abc] 7",
        "host_conline [cho ab] 6",
        "host_conline [echo ab] 1",
        "]echo ab",
        "ab ",
        "host_conline [] 0",
    ]
    return s


@scene
def console_history() -> Scene:
    """Three lines are sent; Up and Down (and Ctrl+P and Ctrl+N) walk the history back and forward to the empty line;
    a line sent twice is kept once, at its latest use."""
    s = new(console_history, frames=170)
    s.cl(120, "toggleconsole")
    for i, word in enumerate(("one", "two", "three")):
        con(s, 121 + 3 * i, f'host_char "echo {word}"', "host_key enter")
    con(
        s,
        131,
        "host_key u_arrow",
        "host_conline",
        "host_key u_arrow",
        "host_conline",
        "host_key d_arrow",
        "host_conline",
        "host_key d_arrow",
        "host_conline",
        "host_key ctrl+p",
        "host_conline",
        "host_key ctrl+p",
        "host_key ctrl+n",
        "host_conline",
        "host_key enter",
        'host_char "echo one"',
        "host_key enter",
        "host_key u_arrow",
        "host_conline",
        "host_key u_arrow",
        "host_conline",
        "host_key u_arrow",
        "host_conline",
    )
    s.prints += [
        "]echo one",
        "]echo two",
        "]echo three",
        "host_conline [echo three] 10",
        "host_conline [echo two] 8",
        "host_conline [] 0",
        "host_conline [echo one] 8",
    ]
    return s


@scene
def console_completion() -> Scene:
    """Tab completes the word typed to a command, or to a cvar when no command starts with it; a word nothing starts
    with is left as it is. The completed line is sent with Enter."""
    s = new(console_completion, frames=150)
    con(
        s,
        120,
        "toggleconsole",
        'host_char "toggleco"',
        "host_key tab",
        "host_conline",
        "host_key enter",
        "host_keydest",
        "toggleconsole",
        'host_char "cl_predi"',
        "host_key tab",
        "host_conline",
        "host_key enter",
        'host_char "zzzz"',
        "host_key tab",
        "host_conline",
    )
    s.prints += [
        "host_conline [/toggleconsole ] 15",
        "host_keydest game",
        "host_conline [/cl_predict ] 12",
        '"cl_predict" is "1"',
        "host_conline [zzzz] 4",
    ]
    return s


@scene
def console_keypad() -> Scene:
    """The keypad in the console: with Num Lock on its number keys type their digits (the text input sends them) and its
    cursor keys do nothing; with Num Lock off they move the cursor, delete and go to the ends;
    Keypad Enter sends the line."""
    s = new(console_keypad, frames=150)
    con(
        s,
        120,
        "toggleconsole",
        'host_char "echo 123"',
        "host_conline",
        "host_key kp_leftarrow kp_home kp_del",
        "host_char X",
        "host_conline",
        "host_key b_space",
        "host_numlock 0",
        "host_key kp_leftarrow",
        "host_key kp_del",
        "host_conline",
        "host_key kp_home",
        "host_conline",
        "host_key kp_end",
        "host_conline",
        "host_key kp_enter",
    )
    s.prints += [
        "host_conline [echo 123] 8",
        "host_conline [echo 123X] 9",
        "host_conline [echo 12] 7",
        "host_conline [echo 12] 0",
        "host_conline [echo 12] 7",
        "]echo 12",
        "12 ",
    ]
    return s


@scene
def console_clear() -> Scene:
    """Ctrl+L clears the console: the text of an earlier line is in it before, and gone after; a line sent after
    it shows."""
    s = new(console_clear, frames=150)
    con(
        s,
        120,
        "set con_loglevel info",
        "toggleconsole",
        "echo before the clear",
        "host_conhas before",
        "host_key ctrl+l",
        "host_conhas before",
        "echo after the clear",
        "host_conhas after",
    )
    s.prints += ["host_conhas [before] 1", "host_conhas [before] 0", "host_conhas [after] 1"]
    return s


@scene
def chat_messagemode() -> Scene:
    """Chat is typed after messagemode: the line is edited (cursor, Backspace), a quote becomes a ~, Escape drops the
    line, and Enter says it to everyone; messagemode2 says it to the team."""
    s = new(chat_messagemode, frames=200)
    s.sv(0, "cmdlog", 1)
    con(
        s,
        130,
        "messagemode",
        "host_keydest",
        'host_char "helo there"',
        "host_chatline",
        "host_key home",
        "host_key r_arrow r_arrow r_arrow",
        "host_char l",
        "host_chatline",
        "host_key end",
        'host_char "!"',
        "host_key b_space",
        "host_key enter",
        "host_keydest",
        "host_chatline",
        "messagemode",
        "host_char a",
        "host_charcode 34",
        "host_char b",
        "host_charcode 34",
        "host_chatline",
        "host_key esc",
        "host_keydest",
        "host_chatline",
        "messagemode2",
        'host_char "team talk"',
        "host_key enter",
    )
    s.prints += [
        "host_keydest message",
        "host_chatline [helo there] 10",
        "host_chatline [hello there] 4",
        "host_keydest game",
        "host_chatline [] 0",
        "host_chatline [a~b~] 4",
        'unnamed: "hello there"',
        '(team) unnamed: "team talk"',
    ]
    s.never.append('unnamed: "a')
    return s


@scene
def chat_paste_quotes() -> Scene:
    """A quote pasted into the chat line (Ctrl+V, Shift+Insert) becomes ~, as a typed one does, so the say arrives
    whole; a quote pasted into the console line stays."""
    s = new(chat_paste_quotes, frames=200)
    s.sv(0, "cmdlog", 1)
    con(
        s,
        130,
        'host_clipboard "a \'b; c"',
        "messagemode",
        "host_key ctrl+v",
        "host_chatline",
        "host_key enter",
        "messagemode",
        "host_char x",
        "host_clipboard \"'y' z\"",
        "host_key shift+ins",
        "host_chatline",
        "host_key enter",
        "toggleconsole",
        "host_clipboard \"say 'q'\"",
        "host_key ctrl+v",
        "host_conline",
        "toggleconsole",
    )
    s.prints += [
        "host_chatline [a ~b; c] 7",
        'unnamed: "a ~b; c"',
        "host_chatline [x~y~ z] 6",
        'unnamed: "x~y~ z"',
        'host_conline [say "q"] 7',
    ]
    s.never += ["unmatched quote", 'unnamed: "a "b']
    return s


@scene
def chat_key_burst() -> Scene:
    """Key events that a stall delivers at once. The chat key's messagemode runs before the keys after it, so they
    are typed into the chat line instead of running their bindings (s is +back), and the chat key's own letter is not
    typed. A burst that ends with Enter says what it typed. A key held from before a burst is released in the chat
    line it opens, and nothing stays held."""
    s = new(chat_key_burst, frames=230)
    s.sv(0, "cmdlog", 1)
    s.cl(30, "bind t messagemode")
    s.cl(31, "bind s +back")
    s.cl(32, "bind w +forward")
    s.cl(130, "host_input t+ =t s+ =s s- t-")
    con(s, 140, "host_keydest", "host_chatline", "host_key enter")
    s.cl(150, "host_input t+ =t h+ =h h- i+ =i i- enter+ enter- t-")
    s.cl(160, "host_keydest")
    s.cl(170, "host_keydown w")
    s.cl(190, "host_input t+ =t w- x+ =x x- t-")
    con(s, 200, "host_anykey after", "host_chatline", "host_key esc")
    s.prints += [
        "host_keydest message",
        "host_chatline [s] 1",
        'unnamed: "s"',
        "host_keydest game",
        'unnamed: "hi"',
        "move 160 0 0 128",
        "move 0 0 0 0",
        "host_anykey after 0",
        "host_chatline [x] 1",
    ]
    s.never += ["move -", 'unnamed: ""']
    return s


@scene
def move_keys() -> Scene:
    """The movement keys are bound and held: forward, back, strafe left and right, jump and crouch, and forward with
    the run key. The game is told each change of the command's moves."""
    s = new(move_keys, frames=420)
    s.sv(0, "cmdlog", 1)
    for key, cmd in (
        ("w", "+forward"),
        ("s", "+back"),
        ("a", "+moveleft"),
        ("d", "+moveright"),
        ("j", "+moveup"),
        ("c", "+movedown"),
        ("r", "+speed"),
    ):
        s.cl(30, f"bind {key} {cmd}")
    frame = 140
    for keys in (("w",), ("s",), ("a",), ("d",), ("j",), ("c",), ("r", "w"), ("r", "d")):
        for k in keys:
            s.cl(frame, f"host_keydown {k}")
        for k in keys:
            s.cl(frame + 25, f"host_keyup {k}")
        frame += 35
    s.prints += [
        "move 160 0 0 128",
        "move -160 0 0 128",
        "move 0 -160 0 128",
        "move 0 160 0 128",
        "move 0 0 200 128",
        "move 0 0 -200 128",
        "move 400 0 0 128",
        "move 0 400 0 128",
        "move 0 0 0 0",
    ]
    return s


@scene
def impulse_bind() -> Scene:
    """A key bound to an impulse: pressing it sends the impulse in the next command, once; the impulse
    command does the same."""
    s = new(impulse_bind, frames=220)
    s.sv(0, "cmdlog", 1)
    s.cl(30, 'bind i "impulse 5"')
    s.cl(31, 'bind o "impulse 2; impulse 7"')
    s.cl(140, "host_key i")
    s.cl(160, "impulse 9")
    s.cl(180, "host_key o")
    # one impulse goes in a command: of two in the same frame the last one is sent
    s.prints += ["impulse 5", "impulse 9", "impulse 7"]
    s.never.append("impulse 2")
    return s


@scene
def key_event_pins() -> Scene:
    """What the key handler does to a key with no screen layer pushed: an unbound mouse button names itself once, an
    arrow key reaches the game as a command when cl_sendarrows is set, a held key's auto-repeat is dropped in the game
    (a binding runs once), and Escape opens the menu without running its +/- binding or counting as a key held down."""
    s = new(key_event_pins, frames=300)
    s.sv(0, "cmdlog", 1)
    s.cl(30, "set cl_sendarrows 1")
    s.cl(31, "set f7n 0")
    s.cl(32, 'alias f7step "set f7n 1; alias f7step f7two"')
    s.cl(33, 'alias f7two "set f7n 2"')
    s.cl(34, "bind f7 f7step")
    s.cl(35, "set pinrun 0")
    s.cl(36, 'alias +pin "set pinrun 1"')
    s.cl(37, 'alias -pin "set pinrun 2"')
    s.cl(38, 'bind escape "+pin"')
    s.cl(140, "host_key aux1")
    s.cl(141, "host_key r_arrow")
    s.cl(150, "host_keydown f7")
    s.cl(151, "host_keydown f7")
    s.cl(152, "host_keyup f7")
    s.cl(160, "f7n")
    s.cl(170, "host_anykey none")
    s.cl(171, "host_keydown w")
    s.cl(172, "host_anykey w")
    s.cl(173, "host_key esc")
    s.cl(174, "host_menu")
    s.cl(175, "host_anykey menu")
    s.cl(176, "host_key esc")
    s.cl(177, "host_menu")
    # closing the menu lets every key go (Key_ClearStates), the held w too, so the count is 0 here
    s.cl(178, "host_anykey closed")
    s.cl(179, "host_keyup w")
    s.cl(180, "host_anykey up")
    s.cl(190, "pinrun")
    s.prints += [
        "AUX1 is unbound, hit F4 to set.",
        'Unknown command "rightarrow"',
        '"f7n" is "1"',
        "host_anykey none 0",
        "host_anykey w 1",
        "host_anykey menu 1",
        "host_anykey closed 0",
        "host_anykey up 0",
        "host_menu depth 1 keys menu",
        "host_menu depth 0 keys game",
        '"pinrun" is "0"',
    ]
    s.never += [
        '"f7n" is "2"',
        '"pinrun" is "1"',
        '"pinrun" is "2"',
        "host_anykey w 2",
        "host_anykey menu 2",
        "host_anykey closed 1",
        "host_anykey up 1",
    ]
    return s


# ---- the menus (keys through host_key; host_menu says how many are open) ----


@scene
def menu_main_walk() -> Scene:
    """Escape opens the main menu in a game; Down and Enter open the options menu, Escape goes back one menu at a time
    and closes the last one. The list remembers its place: Enter opens the options menu again (Right raises the effects
    volume there). The quit menu opens from the end of the list and N leaves it."""
    s = new(menu_main_walk, frames=260)
    con(
        s,
        140,
        "host_menu",
        "host_key esc",
        "host_menu",
        "host_key d_arrow d_arrow enter",
        "host_menu",
        "host_key esc",
        "host_menu",
        "host_key esc",
        "host_menu",
    )
    con(
        s,
        170,
        "host_key esc enter r_arrow",
        "s_volume",
        "host_key esc",
        "host_key d_arrow d_arrow enter",
        "host_menu",
        "host_key n",
        "host_menu",
        "host_key esc",
        "host_menu",
    )
    s.prints += [
        "host_menu depth 0 keys game",
        "host_menu depth 1 keys menu",
        "host_menu depth 2 keys menu",
        '"s_volume" is "0.800000"',
    ]
    return s


@scene
def menu_multiplayer_walk() -> Scene:
    """From the main menu to the multiplayer menu: the join-server screen opens and searches (the host asks no master
    server), the start-server screen opens, player setup stays shut (the content has no player models); Escape goes
    back one menu at a time."""
    s = new(menu_multiplayer_walk, frames=300)
    s.home_files["maps.lst"] = 'gen_rooms "Generated rooms"\n'
    con(
        s,
        140,
        "host_key esc",
        "host_key d_arrow",
        "host_menu",
        "host_key enter",
        "host_menu",
        "host_key enter",
        "host_menu",
        "host_key esc",
        "host_menu",
        "host_key d_arrow",
        "host_menu",
        "host_key enter",
        "host_menu",
        "host_key esc",
        "host_menu",
        "host_key d_arrow",
        "host_menu",
        "host_key enter",
        "host_menu",
        "host_key esc",
        "host_menu",
        "host_key esc",
        "host_menu",
    )
    s.prints += [
        "host_menu depth 2 keys menu",
        "host_menu depth 3 keys menu",
        "host_menu depth 1 keys menu",
        "host_menu depth 0 keys game",
        "pinging broadcast...",
        'Unknown command "downarrow"',
    ]
    s.never.append("master server")
    return s


@scene
def menu_options_walk() -> Scene:
    """The options menu: a slider, lists and toggles are moved with the arrow keys and each sets its cvar; Enter on the
    console item opens the console; Escape leaves the menu."""
    s = new(menu_options_walk, frames=300)
    # more than seven arrow keys in a frame: protocol 32's server runs seven client commands of a packet, KPNP all
    s.localtwin = False
    con(
        s,
        140,
        "menu_options",
        "host_menu",
        "host_key r_arrow",
        "s_volume",
        "host_key d_arrow d_arrow d_arrow d_arrow d_arrow r_arrow",
        "m_pitch",
        "host_key d_arrow r_arrow",
        "freelook",
        "host_key d_arrow d_arrow d_arrow r_arrow",
        "cl_run",
        "host_key d_arrow d_arrow d_arrow d_arrow d_arrow d_arrow l_arrow",
        "hudtalk",
        "host_key d_arrow d_arrow d_arrow l_arrow",
        "con_brightness",
        "host_key " + " ".join(["d_arrow"] * 13) + " enter",
        "host_menu",
        "host_keydest",
    )
    s.prints += [
        "host_menu depth 1 keys menu",
        '"s_volume" is "0.800000"',
        '"m_pitch" is "-0.022000"',
        '"freelook" is "1"',
        '"cl_run" is "1"',
        '"hudtalk" is "0"',
        '"con_brightness" is "0.900000"',
        "host_menu depth 0 keys console",
        "host_keydest console",
    ]
    return s


@scene
def menu_keys_bind() -> Scene:
    """The controls menu: Enter on an action then a key binds the key to it; another key for the next action; a new key
    for an action replaces its old one; Backspace clears an action's key."""
    s = new(menu_keys_bind, frames=300)
    con(
        s,
        140,
        "menu_keys",
        "host_key enter",
        "host_key x",
        "bind x",
        "host_key d_arrow",
        "host_key enter",
        "host_key y",
        "bind y",
        "host_key enter",
        "host_key z",
        "bind y",
        "bind z",
        "host_key b_space",
        "bind z",
        "host_key esc",
        "host_menu",
    )
    s.prints += [
        '"x" = "+attack"',
        '"y" = "+forward"',
        '"y" = ""',
        '"z" = "+forward"',
        '"z" = ""',
        "host_menu depth 0 keys game",
    ]
    return s


@scene
def menu_addressbook_fields() -> Scene:
    """The address book: text typed into its fields (digits, a dot and the keypad's keys, which a field reads as
    digits), Backspace, the cursor to another field with Down, and Escape, which stores the fields in the adr cvars."""
    s = new(menu_addressbook_fields, frames=300)
    con(
        s,
        140,
        "menu_addressbook",
        "host_key 1 2 7 . 0 . 0 . 1",
        "host_key b_space b_space",
        "host_key d_arrow",
        "host_key 1 0 . kp_home kp_end kp_pgdn kp_del kp_ins",
        "host_key esc",
        "adr0",
        "adr1",
        "host_menu",
    )
    s.prints += ['"adr0" is "127.0.0"', '"adr1" is "10.713.0"', "host_menu depth 0 keys game"]
    return s


@scene
def menu_dmoptions_toggles() -> Scene:
    """The deathmatch options menu: a toggle changes the dmflags cvar by its own bit and back again (falling damage is
    stored the other way round: the bit means no falling damage)."""
    s = new(menu_dmoptions_toggles, frames=300)
    con(
        s,
        140,
        "set dmflags 0",
        "menu_dmoptions",
        "host_key l_arrow",
        "dmflags",
        "host_key r_arrow",
        "dmflags",
        "host_key d_arrow r_arrow",
        "dmflags",
        "host_key l_arrow",
        "dmflags",
        "host_key esc",
        "host_menu",
    )
    s.prints += ['"dmflags" is "8"', '"dmflags" is "0"', '"dmflags" is "4"', "host_menu depth 0 keys game"]
    return s


@scene
def menu_load_save_start() -> Scene:
    """The load, save and start-server menus open from the console and close with Escape; the start-server menu reads
    the map list and its keys move over the map and the rules."""
    s = new(menu_load_save_start, frames=300)
    s.home_files["maps.lst"] = 'gen_rooms "Generated rooms"\n'
    con(
        s,
        140,
        "menu_loadgame",
        "host_menu",
        "host_key d_arrow d_arrow",
        "host_key esc",
        "menu_savegame",
        "host_menu",
        "host_key d_arrow",
        "host_key esc",
        "menu_startserver",
        "host_menu",
        "host_key r_arrow l_arrow d_arrow d_arrow r_arrow",
        "host_key esc",
        "host_menu",
    )
    s.prints += ["host_menu depth 1 keys menu", "host_menu depth 0 keys game"]
    return s


@scene
def menu_maps_missing() -> Scene:
    """With no map list, the start-server screen cannot open: the error ("couldn't find maps.lst") drops the game and
    closes every menu."""
    s = new(menu_maps_missing, frames=200)
    con(s, 140, "host_key esc d_arrow enter d_arrow", "host_menu", "host_key enter", "host_menu")
    s.prints += ["host_menu depth 2 keys menu", "ERROR: couldn't find maps.lst", "host_menu depth 0 keys game"]
    return s


@scene
def menu_maplist_lf() -> Scene:
    """The start-server menu reads a maps.lst whose lines end with line feeds only, the last one all in capitals, and
    offers every map of it: the first, the second and the third, which is the last, are each chosen and started (the
    maps are not on disk, so each start ends in a message naming the map)."""
    s = new(menu_maplist_lf)
    # more than seven arrow keys in a frame: protocol 32's server runs seven client commands of a packet, KPNP all
    s.localtwin = False
    s.home_files["maps.lst"] = 'aaa "Alpha"\nbbb "Beta"\nCCC "GAMMA"\n'
    for n in range(3):
        # the menu keeps its cursor on "begin" from the round before: Down from there wraps to the map list
        keys = ["d_arrow"] * (n > 0) + ["r_arrow"] * n + ["d_arrow"] * 9 + ["enter"]
        con(s, 140 + 20 * n, "menu_startserver", "host_key " + " ".join(keys))
    s.prints += ["Can't find maps/AAA.bsp", "Can't find maps/BBB.bsp", "Can't find maps/CCC.bsp"]
    return s


@scene
def menu_startserver_after_logo() -> Scene:
    """With developer set (no loading plaque), a timed still image finishes and opens the main menu, then the
    start-server menu starts a map: the still image stops on the level change so it does not push the main menu back
    over the running game."""
    s = new(menu_startserver_after_logo, frames=1300)
    s.home_files["maps.lst"] = f'{MAP} "Generated rooms"\n'
    s.cl(10, "set developer 1")
    s.sv(12, "changemap", "gen_icon.tga")
    # 9 s after gen_icon.tga starts (~frame 1030), its fade ends and opens the main menu; then start a server from it
    con(
        s,
        1080,
        "host_layer cinematic",
        "host_menu",
        "host_key d_arrow enter d_arrow enter u_arrow enter",
    )
    con(s, 1250, "host_layer cinematic", "host_menu")
    s.prints += [
        "host_layer cinematic playing frame -1",
        "host_menu depth 1 keys menu",
        "host_layer cinematic off frame 0",
        "host_menu depth 0 keys game",
    ]
    s.never += ["Can't find maps/"]
    return s


@scene
def menu_fields_long() -> Scene:
    """The server sets the player's name, the first address book entry, the host name, the time limit and the extras
    to 120 characters each; the player setup (the home folder has one player model), the address book and the
    start-server menus then open and show the settings, each field holding the first 79 characters (the size of its
    text), and close again; leaving the player setup sets the name to its field's text."""
    s = new(menu_fields_long, frames=300)
    s.home_files["maps.lst"] = 'gen_rooms "Generated rooms"\n'
    for part in ("body.mdx", "body_001.tga", "head_001.tga", "legs_001.tga"):
        s.home_files[f"players/male_thug/{part}"] = b""
    long = "A" * 120
    for name in ("name", "adr0", "hostname", "timelimit", "extras"):
        s.sv(ENTER, "stuff", f"set {name} {long}\n")
    for k, menu in enumerate(("menu_playerconfig", "menu_addressbook", "menu_startserver")):
        con(s, 140 + 30 * k, menu, "host_menu")
        con(s, 160 + 30 * k, "host_key esc", "host_menu")
    s.cl(240, "name")
    s.prints += ["host_menu depth 1 keys menu", "host_menu depth 0 keys game", f'"name" is "{long[:79]}"']
    return s


# ---- casings and the view weapon's animation events (client/cl_casings.c, cl_anim.c, cl_animcore.c) ----

BOX_FRAMES, BOX_EJECT = BOX.removesuffix(".md2") + ".frames", BOX.removesuffix(".md2") + ".eject"
EJECT_FILE = f"model = {CUBE}\nport = 8, -4, 0\nspeed = 120, 10\nlife = 2\nfade = 0.5\n"


def casing_counts(events: int, ejected: int, expired: int, impacts: int, rests: int) -> str:
    """cl_casinglist's counters line, with nothing dropped, evicted, sounded or hidden"""
    return (
        f"events {events}, ejected {ejected}, dropped (no weapon) 0, dropped/removed in solid 0, evicted 0, "
        f"expired {expired}, impacts {impacts}, sounds 0, rests {rests}, hitch steps dropped 0, hidden shells 0"
    )


@scene
def casings_eject() -> Scene:
    """The view weapon's eject events: the weapon (a model whose .frames has two eject events) steps through its frames;
    each event throws a casing from the port, the casings fall, hit the floor and come to rest; cl_casinglist counts
    them. A debug ejection adds more."""
    s = new(casings_eject, frames=420)
    s.home_files[BOX_FRAMES] = "event frame 0.5 eject\nevent frame 2.5 eject\n"
    s.home_files[BOX_EJECT] = EJECT_FILE
    s.cl(20, "set cl_casingseed 7")
    s.sv(0, "model", BOX)  # registered with the map: the casings are loaded then, for the models it holds
    s.sv(ENTER, "ps", "gun", BOX)
    s.sv(ENTER, "ps", "part", 0, BOX)  # (the client takes the view weapon's declaration from its first model part)
    for k in range(40):
        s.sv(ENTER + 2 + k, "ps", "gunframe", k % 4)
    s.cl(300, "cl_casinglist")
    s.cl(305, "cl_casingeject 3")
    s.cl(380, "cl_casinglist")
    s.prints += [
        "casings: on; 1 loaded, 0 pending",
        f"{BOX_EJECT}: model {CUBE}, port 8 -4 0, 10 ejected, 10 live",
        casing_counts(events=10, ejected=10, expired=0, impacts=11, rests=1),
        f"{BOX_EJECT}: model {CUBE}, port 8 -4 0, 17 ejected, 13 live",
        casing_counts(events=14, ejected=17, expired=4, impacts=21, rests=3),
    ]
    return s


def wav(ms: int = 40, rate: int = 11025) -> bytes:
    """a mono 16-bit sound of a tone, as a .wav file"""
    n = rate * ms // 1000
    data = b"".join(struct.pack("<h", int(8000 * math.sin(i * 0.3))) for i in range(n))
    head = (
        b"RIFF"
        + struct.pack("<I", 36 + len(data))
        + b"WAVEfmt "
        + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16)
    )
    return head + b"data" + struct.pack("<I", len(data)) + data


def cued_wav(frames: int, rate: int, start: int | None, length: int | None = None) -> bytes:
    """a mono 16-bit sound of a tone, FRAMES samples long, as a .wav file with a cue point at START (none: no cue
    chunk) and, with LENGTH, a LIST "mark" chunk holding the loop's length (as the 1999 loader reads one)"""
    data = b"".join(struct.pack("<h", int(8000 * math.sin(i * 0.3))) for i in range(frames))
    chunks = [b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16)]
    if start is not None:
        chunks.append(b"cue " + struct.pack("<IIIIIIII", 28, 1, 1, start, 0x61746164, 0, 0, start))
    if length is not None:
        mark = b"adtl" + b"ltxt" + struct.pack("<III", 20, 1, length) + b"mark" + bytes(12)
        chunks.append(b"LIST" + struct.pack("<I", len(mark)) + mark)
    chunks.append(b"data" + struct.pack("<I", len(data)) + data)
    body = b"WAVE" + b"".join(chunks)
    return b"RIFF" + struct.pack("<I", len(body)) + body


@scene
def sound_loop_empty() -> Scene:
    """Sounds left with a loop of no samples: one whose loop starts at its end (a mark of length 0) and one whose loop
    start halving from 44100 Hz rounds to its end, each played on an entity, play once; an entity's loop sound of one
    sample at 44100 Hz, which halving leaves with none, is not played."""
    s = new(sound_loop_empty, frames=300)
    s.home_files["sound/gen/mark0.wav"] = cued_wav(16, 22050, 4, 0)
    s.home_files["sound/gen/halved.wav"] = cued_wav(15, 44100, 14)
    s.home_files["sound/gen/one.wav"] = cued_wav(1, 44100, None)
    s.sv(0, "spawn", 3, BOX, 128, 128, 24)
    s.sv(0, "set", 3, "sound", "gen/one.wav")
    s.sv(ENTER, "sound", 3, 0, "gen/mark0.wav", 1, 0, 0)
    s.sv(ENTER + 5, "sound", 3, 0, "gen/halved.wav", 1, 0, 0)
    return s


@scene
def sound_table_grows() -> Scene:
    """The server sends `play` lines with 1600 new sound names, which take four of the sound table's blocks of 512, then
    changes ten sound configstrings to new names: every name is registered, and the game goes on. The map then changes
    to one with a sound of its own (an entity's sound as the map spawns), which the client registers in place of the
    sounds of the map before."""
    s = new(sound_table_grows, frames=700)
    # a level change: protocol 32 reconnects at it (its level begins five frames later), KPNP keeps the connection
    s.localtwin = False
    names = [f"z{k:04d}" for k in range(1600)]
    for k in range(0, len(names), 35):  # 35 names to a line
        s.sv(ENTER + k // 70, "stuff", "play " + " ".join(names[k : k + 35]) + "\n")
    for k in range(10):
        s.sv(ENTER + 25, "cs", "sound", 300 + k, f"gen/cs{k}.wav")
    s.cl(355, "soundlist")  # after the configstrings of server frame ENTER + 25, before the map change
    s.sv(ENTER + 30, "changemap", MAP)
    s.sv(0, "spawn", 3, BOX, 128, 128, 24)
    s.sv(0, "sound", 3, 0, "gen/fresh.wav", 1, 0, 0)
    s.cl(640, "soundlist")
    s.prints += [
        "  not loaded  : z1599.wav",  # (none of the files exists: each name is registered)
        "  not loaded  : gen/cs9.wav",
        "  not loaded  : gen/fresh.wav",
    ]
    s.never += ["sound table", "out of sfx_t", "is not loaded"]
    return s


@scene
def sound_vid_restart_window() -> Scene:
    """A video restart clears the world's registration (host_unprep, as sdl/vid_sdl.c does) while the sounds of the map
    stay, and a sound configstring arrives in the same frame, before the world is registered again: the client
    registers the sound, as it does at any other time while the map is in play."""
    s = new(sound_vid_restart_window, frames=500)
    s.cl(171, "host_unprep")  # the frame in which the configstring of server frame 20 arrives
    s.sv(20, "cs", "sound", 300, "gen/window.wav")
    s.cl(400, "soundlist")
    s.prints += ["  not loaded  : gen/window.wav"]  # (the file does not exist: the name is registered)
    return s


@scene
def anim_events_sound() -> Scene:
    """The view weapon's sound events: a model whose .frames has a sound event and a quieter one; the server steps its
    frames, the client starts each sound at the sample the frame names, before the frame is on screen where the mixer is
    ahead (predicted from the frames so far), and confirms it when the frame arrives. The animation tracker counts what
    it saw."""
    s = new(anim_events_sound, frames=420)
    s.home_files[BOX_FRAMES] = "event frame 0.5 sound gen/tick.wav\nevent frame 2.5 sound gen/tick.wav volume -6\n"
    s.home_files["sound/gen/tick.wav"] = wav()
    s.cl(20, "set cl_animdebug 1")
    s.sv(0, "model", BOX)
    s.sv(ENTER, "ps", "gun", BOX)
    s.sv(ENTER, "ps", "part", 0, BOX)
    for k in range(40):
        s.sv(ENTER + 2 + k, "ps", "gunframe", k % 4)
    s.cl(300, "cl_animstats")
    s.prints += [
        "anim event obs sf=11 cl=1000 gen/tick.wav T=1050.000 pos=0.500 shift=3087",
        "anim event obs sf=13 cl=1200 gen/tick.wav T=1250.000 pos=2.500 shift=3087",
        "animation tracker: 23 observations (8 resets, 0 server-frame gaps), 0 triggers (0 catch-ups), 0 requests",
        "view weapon: tracked; 0 other entities tracked",
    ]
    return s


# ---- the demo player (client/cl_demoplay.c) ----


@scene
def demo_rewind() -> Scene:
    """A demo recorded in the session is played back and the mouse wheel controls it: a notch slows it to half speed,
    and it stops at its end (cl_demowait); a notch on the stopped demo goes back a second (the server reads the demo
    again up to the earlier message, and the client takes the messages in), another goes back to the first message,
    Ctrl goes back a message (there is none before the first) or plays one and stops, Shift with a notch down on the
    stopped demo plays it again from its start, and notches up double its speed."""
    s = new(demo_rewind, frames=700)
    s.localtwin = False  # a demo recorded in the session: record writes a .kpnp over KPNP, and demomap plays a .dm2
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.sv(ENTER, "glide", 3, 0, 8, 0, 0, 0, 0, 40)
    s.cl(30, "set cl_demowait 1")
    s.cl(60, "record rw")
    s.cl(190, "stop")
    s.cl(200, "demomap rw.dm2")
    # at normal speed, a message every 100 ms (10 host frames)
    for frame in range(205, 330, 10):
        s.cl(frame, "host_demo")
    s.prints += ["host_demo playing 1 speed 1 messages 1", "host_demo playing 1 speed 1 messages 12"]
    # a notch is taken a frame at a time; one that goes back needs 200 ms (20 host frames) since the speed changed
    for frame, key, after in (
        (330, "mwheel_d", "speed 0.5 messages 13"),  # half speed, and stopped at the last message (13) by 360
        (360, "mwheel_d", "speed 0 messages 3"),  # back one second (10 messages)
        (400, "mwheel_d", "speed 0 messages 1"),  # back to the first message
        (440, "ctrl+mwheel_d", "speed 0 messages 1"),  # back one message: there is none
        (470, "ctrl+mwheel_u", "speed 0 messages 2"),  # one message on, and stopped
        (500, "shift+mwheel_d", "speed 1 messages 0"),  # from the start again
        (540, "mwheel_u", "speed 2 messages 5"),  # double speed
        (560, "mwheel_u", "speed 4 messages 11"),  # double again
    ):
        s.cl(frame, f"host_key {key}")
        s.cl(frame + 8, "host_demo")
        s.prints.append(f"host_demo playing 1 {after}")
    return s


@scene
def demo_write_error() -> Scene:
    """A recording that cannot be written: demos/full.dm2 in the home folder is a link to /dev/full (Linux), where
    every write fails. Sixty entities move up and down and sideways while the client records, so the recording grows
    by about 4 KiB a second (to 21,287 bytes by its stop, past 16 KiB: the same scene recording to an ordinary file,
    measured on linux-gcc) and the C library's buffer is written out while it records: the client ends the recording
    with a line naming the file on the frame after the write that failed, and the stop finds no recording."""
    s = new(demo_write_error, frames=600)
    s.localtwin = False  # records demos/full.dm2, a link to /dev/full: over KPNP record writes a .kpnp
    s.home_links["demos/full.dm2"] = "/dev/full"
    for n in range(60):
        s.sv(0, "spawn", FIRST + n, CUBE, 150 + 16 * (n % 6), 40 + 18 * (n // 6), 16)
    for step in range(5):
        sign = 1 if step % 2 == 0 else -1
        for n in range(60):
            s.sv(ENTER + 10 * step, "glide", FIRST + n, sign, 0, sign, 0, 10, 0, 10)
    s.cl(60, "record full")
    s.cl(560, "stop")
    s.prints.append("Not recording a demo.")
    s.log_count[r'ev=print msg="The recording ended: \S*/main/demos/full\.dm2 could not be written'] = 1
    return s


def demo_file(messages: list[bytes]) -> bytes:
    """a demo file: each server message after its length, then the length -1 that ends it"""
    return b"".join(struct.pack("<i", len(m)) + m for m in messages) + struct.pack("<i", -1)


@scene
def demo_entity_count() -> Scene:
    """A protocol 32 demo whose frames grow past the 2048 entity states a frame can hold: each frame after the first
    is a delta from the one before, so it carries that frame's states over, and each adds 400 records of one entity
    number, higher than the numbers before it. The sixth frame would hold 2400; the client refuses it when its 2049th
    state arrives, and the server playing the demo stops."""
    # the message, configstring and player state numbers of qcommon/qcommon.h and game/q_shared.h
    svc_stufftext, svc_serverdata, svc_configstring, svc_playerinfo = 13, 14, 15, 19
    svc_packetentities, svc_frame, cs_name, cs_models, ps_fov = 20, 22, 0, 32, 1 << 12
    start = [
        struct.pack("<BiiB", svc_serverdata, 32, 1, 1) + b"\0" + struct.pack("<h", 0) + b"count\0",
        struct.pack("<Bh", svc_configstring, cs_name) + b"count\0",
        struct.pack("<Bh", svc_configstring, cs_models + 1) + f"maps/{MAP}.bsp\0".encode(),
        bytes([svc_stufftext]) + b"precache\n\0",
    ]
    # the player's state: a field of view, and no stats
    player = struct.pack("<BhBi", svc_playerinfo, ps_fov, 90, 0)
    frames = [
        struct.pack("<Biibb", svc_frame, n, n - 1 if n > 1 else -1, 0, 0)
        + player
        + bytes([svc_packetentities])
        + bytes([0, 10 + n]) * 400  # records with no fields: no bits, then the entity's number
        + b"\0\0"  # the record of number 0 that ends them
        for n in range(1, 7)
    ]
    s = new(demo_entity_count)
    s.home_files["demos/count.dm2"] = demo_file(start + frames)
    s.cl(30, "demomap count.dm2")
    s.cl(150, "host_state")
    s.prints += ["ERROR: CL_FrameState: more than 2048 entity states in a frame", "host_state client 1 server 0"]
    return s


# ---- the frame events (client/kpframe.c; host_frameevents: host/frameevents.c) ----


def events_line(
    assembling: int,
    assembled: int,
    hud: int,
    flags: int,
    epoch: int,
    *,
    drawn: int,
    added: int | None = None,
    eyes: int = 0,
) -> str:
    """host_frameevents' summary of an interval: two observers saw the same counts, the scene events in the order they
    registered and HudDrawing in the order of its sides, the first added an entity at each SceneAssembled, the events
    of one frame shared one framecount, and the add from the command itself, outside the events, was refused. FrameDrawn
    (second observer only) came once in each client frame that ran, none of the entities it tried to add was taken, and
    its values had no scene, view or HUD part. The sizes are those of the host's last HudDrawing (none: 0)"""
    size = "screen 640x480 hud 640x480 scale 1" if hud else "screen 0x0 hud 0x0 scale 0"
    return (
        f"host_frameevents assembling {assembling} assembled {assembled} hud {hud} drawn {drawn} flags {flags} "
        f"epoch {epoch} eyes {eyes} order ab added {assembled if added is None else added} refused 0 outside 0 {size}"
    )


KPF_ACTIVE, KPF_PAUSED, KPF_DEMO = 1, 2, 4


@scene
def frame_events() -> Scene:
    """The client's frame events: two observers registered by host_frameevents are called, A before B, at each scene
    built (SceneAssembling and SceneAssembled), and in HudDrawing at each view drawn, B before the status display and A
    after it. While the game is paused (the pause command takes in kphost) no scene is built but the view is still
    drawn, so HudDrawing goes on; in the main menu, which also pauses a single-player game, and with no game, neither
    comes. B also has FrameDrawn, which comes once in every client frame that runs: in the menu, in the frames of the
    loading plaque and with no game too, where nothing else does; the entity B tries to add in it is refused. A map
    change raises the epoch; once A is removed B goes on alone. A adds a box in front of the view at each
    SceneAssembled."""
    s = new(frame_events, frames=700)
    # a level change: protocol 32 reconnects at it (its level begins five frames later), KPNP keeps the connection
    s.localtwin = False
    s.cl(150, "host_frameevents on")
    s.cl(200, "host_frameevents")
    s.cl(210, "pause")
    s.cl(211, "host_frameevents")
    s.cl(260, "host_frameevents")
    s.cl(270, "pause")
    s.cl(271, "host_frameevents")
    s.cl(320, "host_frameevents")
    s.cl(330, "map gen_rooms2")
    s.cl(450, "host_frameevents")
    s.cl(460, "host_key esc")
    s.cl(461, "host_frameevents")
    s.cl(510, "host_frameevents")
    s.cl(520, "host_key esc")
    s.cl(530, "host_frameevents off")
    s.cl(531, "host_frameevents")
    s.cl(580, "host_frameevents")
    s.cl(590, "disconnect")
    s.cl(591, "host_frameevents")
    s.cl(640, "host_frameevents")
    # one line for each print above: the interval since the print before it. The epoch is 1 from the connection, 2
    # after the map change; it prints -1 for an interval with no event. The frame of the disconnect does not run (the
    # rate limit of a client with no server). FrameDrawn counts the frames of the interval, the loading plaque's
    # included. The HUD is drawn in the frames a pause leaves with no scene, and in the frame the pause or the menu
    # comes in.
    on, paused = KPF_ACTIVE, KPF_ACTIVE | KPF_PAUSED
    s.prints += [
        events_line(50, 50, 50, on, 1, drawn=50),  # 50 frames, each a scene
        events_line(10, 10, 11, paused, 1, drawn=11),  # the pause comes in the 11th frame: no scene in it
        events_line(0, 0, 49, paused, 1, drawn=49),  # paused: no scene, and the HUD is drawn
        events_line(1, 1, 11, paused, 1, drawn=11),  # unpaused in the 11th frame
        events_line(49, 49, 49, on, 1, drawn=49),
        events_line(109, 109, 109, on, 2, drawn=112),  # the map change: frames of the loading plaque have no scene
        events_line(10, 10, 11, paused, 2, drawn=11),  # the menu pauses a single-player game in the 11th frame
        events_line(0, 0, 0, 0, -1, drawn=49),  # in the menu: no scene
        events_line(11, 11, 11, on, 2, drawn=21, added=10),  # the menu closes; A is removed before the last frame
        events_line(49, 49, 49, on, 2, drawn=49, added=0),  # B alone
        events_line(10, 10, 10, on, 2, drawn=10, added=0),
        events_line(0, 0, 0, 0, -1, drawn=49),  # no game: no scene
    ]
    return s


@scene
def frame_events_demo() -> Scene:
    """The frame events in a demo: the same observers are called while the game is recorded; while the recording made
    in the session is played, through its start and a notch of the wheel that goes back a second, only FrameDrawn is,
    once in every frame."""
    s = new(frame_events_demo, frames=700)
    s.localtwin = False  # a demo recorded in the session: record writes a .kpnp over KPNP, and demomap plays a .dm2
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.sv(ENTER, "glide", 3, 0, 8, 0, 0, 0, 0, 40)
    s.cl(30, "set cl_demowait 1")
    s.cl(40, "host_frameevents on")
    s.cl(60, "record rw")
    s.cl(190, "stop")
    s.cl(200, "demomap rw.dm2")
    s.cl(201, "host_frameevents")
    s.cl(260, "host_frameevents")
    s.cl(330, "host_key mwheel_d")  # half speed
    s.cl(359, "host_frameevents")
    s.cl(360, "host_key mwheel_d")  # back one second
    s.cl(380, "host_frameevents")
    # kphost's demo playback draws no scene (the screen stays disabled, as in demo_rewind), so after the first interval
    # no scene event comes: the scene shows that none does through a demo's start and a rewind, while FrameDrawn goes on
    s.prints += [
        events_line(161, 161, 161, KPF_ACTIVE, 1, drawn=161),
        events_line(0, 0, 0, 0, -1, drawn=50),
        events_line(0, 0, 0, 0, -1, drawn=99),
        events_line(0, 0, 0, 0, -1, drawn=21),
    ]
    return s


@scene
def frame_events_demo_rewind() -> Scene:
    """A demo rewound while the view is paused: the recording made in the session is played with the observers on (with
    developer set, which keeps the screen on through the demo's start), the view is paused, and a notch of the wheel
    goes back a second. The rewind makes the view again: the new epoch has one scene, before its HudDrawing, as the
    frame events' contract has it, and the observers' check of that has not failed."""
    s = new(frame_events_demo_rewind, frames=700)
    s.localtwin = False  # a demo recorded in the session: record writes a .kpnp over KPNP, and demomap plays a .dm2
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.sv(ENTER, "glide", 3, 0, 8, 0, 0, 0, 0, 40)
    s.cl(30, "set cl_demowait 1")
    s.cl(31, "set developer 1")
    s.cl(60, "record rw")
    s.cl(190, "stop")
    s.cl(200, "demomap rw.dm2")
    s.cl(201, "host_frameevents on")
    s.cl(260, "host_frameevents")
    s.cl(300, "set paused 1")
    s.cl(330, "host_key mwheel_d")  # half speed
    s.cl(340, "host_key mwheel_d")  # stopped
    s.cl(369, "host_frameevents")
    s.cl(370, "host_key mwheel_d")  # back one second
    s.cl(375, "host_demo")
    s.cl(400, "host_frameevents")
    # the interval of the demo's start (the flags have the demo's bit), the paused interval to the rewind, the demo
    # stopped at its first message, and the interval after the rewind: epoch 3, one scene, the HUD drawn in every frame
    s.prints += [
        events_line(48, 48, 48, KPF_ACTIVE | KPF_DEMO, 2, drawn=50),
        events_line(40, 40, 109, KPF_ACTIVE | KPF_PAUSED | KPF_DEMO, 2, drawn=109),
        "host_demo playing 1 speed 0 messages 1",
        events_line(1, 1, 31, KPF_ACTIVE | KPF_PAUSED | KPF_DEMO, 3, drawn=31),
    ]
    return s


@scene
def frame_events_lights() -> Scene:
    """A module's lights in the scene: host_scenelights registers an observer whose SceneAssembled adds 65 point
    lights in a row, more than the client keeps in one block of its list, then changes the colour of its first light
    through the pointer it took before adding the others, hides its second and reads its third back with its source.
    The pointer still names the first light and the change is drawn; the hidden light is not sent. The replay record
    has the lights of each scene."""
    s = new(frame_events_lights)
    s.cl(100, "host_scenelights on")
    s.cl(200, "host_scenelights")
    s.prints.append("host_scenelights scenes some added 65 first_kept 1 hidden 1 read 1")
    return s


def scene_entries_lines(*, chase: bool) -> list[str]:
    """What host_frameevents scene finds in the last scene of an interval (see the scene). The count is the number of
    entries KP_SceneEntity gives, none beyond it; the first observer's SceneAssembling began with no entry and the
    second's with the first's. The entries by kind: the player's own body (three parts, a server entity) only with the
    chase camera, which has no view weapon; the client's own are a beam and the casings. The server entities' parts in
    list order; the playernum and the player's entries; what the first observer did (4 entries hidden and marked, 1 part
    changed, 1 model swapped, 4 info sizes giving what they promise); what the second saw of that, and its own entry;
    what the renderer got: every entry that was not hidden, and none that was."""
    player = 3 if chase else 0
    server = 11 + player
    local = 7 if chase else 6
    count = server + (0 if chase else 1) + local + 1  # (and the module entry the first observer adds early)
    return [
        f"host_frameevents list count {count} walked {count} past_end 0 early a 0 b 1",
        (
            f"host_frameevents kinds server {server} viewweapon {0 if chase else 1} local {local} "
            f"(beams 1 casings {local - 1}) module 1 stray 0"
        ),
        f"host_frameevents server{' 1:0,1,2' if chase else ''} 2:W 3:W 4:W,0,1,2 5:W,S 6:W 7:W,A",
        f"host_frameevents viewweapon parts{'' if chase else ' 0'} playernum 1 own entries {player}",
        "host_frameevents edits hidden 4 marked 4 tinted 1 swapped 1 sizes 5",
        "host_frameevents order a 1 b 1 eyes pairs 0 same 0",
        f"host_frameevents second count {count + 3} hidden 4 of_a 4 of_b 1 of_none 0 half 1 swapped 1 anim 0",
        f"host_frameevents rendered {count} expected {count} missing 0 hidden_drawn 0 extra 0 half 1",
    ]


@scene
def frame_events_scene_entries() -> Scene:
    """The scene's entries as modules use them (host_frameevents scene): the first observer lists and changes them, the
    second reads what the first did, and the renderer's list is what is left. Server entities: one hidden and replaced,
    one of three model parts with one part changed, one with a colour shell (hidden), one drawn with another model, one
    with an attached model (hidden); the view weapon, a laser beam and the casings are the client's. The player's body
    is not in the list in first person; with the chase camera it is."""
    s = new(frame_events_scene_entries, frames=400)
    s.home_files[BOX_FRAMES] = "event frame 0.5 eject\nevent frame 2.5 eject\n"
    s.home_files[BOX_EJECT] = EJECT_FILE
    s.cl(20, "set cl_casingseed 7")
    for part in ("head", "legs", "body"):
        s.home_files[f"players/male_thug/{part}.mdx"] = "x"  # (the null renderer takes any file as the model)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.sv(0, "spawn", 4, TWOBOX, 190, 128, 0)
    s.sv(0, "set", 4, "part", 0, TWOBOX, 0)
    s.sv(0, "set", 4, "part", 1, BOX, 0)
    s.sv(0, "set", 4, "part", 2, CUBE, 0)
    s.sv(0, "spawn", 5, BALL, 230, 128, 0)
    s.sv(0, "set", 5, "effects", EF_COLOR_SHELL)
    s.sv(0, "set", 5, "renderfx", RF_SHELL_GREEN)
    s.sv(0, "spawn", 6, BOX, 180, 200, 0)
    s.sv(0, "spawn", 7, CUBE, 130, 200, 0)
    s.sv(0, "set", 7, "effects", EF_POWERSCREEN)
    s.sv(ENTER, "ps", "gun", BOX)
    s.sv(ENTER, "ps", "part", 0, BOX)
    for k in range(30):
        s.sv(ENTER + 2 + k, "ps", "gunframe", k % 4)
        te(s, ENTER + 2 + k, "BFG_LASER", 30, 60, 100, 220, 60, 100)
    s.sv(ENTER + 15, "ps", "pm_flags", PMF_CHASECAM)
    s.cl(150, "host_frameevents scene")
    s.cl(200, "host_frameevents")
    s.cl(300, "host_frameevents")
    s.never.append("host_frameevents error")  # (a registrant's check that failed)
    s.prints += [
        events_line(50, 50, 50, KPF_ACTIVE | 16, 1, drawn=50),
        *scene_entries_lines(chase=False),
        events_line(100, 100, 100, KPF_ACTIVE | 16, 1, drawn=100),
        *scene_entries_lines(chase=True),
    ]
    return s


@scene
def frame_events_scene_stereo() -> Scene:
    """The scene's entries with cl_stereo on: the two eyes' scenes, built one after the other in each frame, have the
    same entries by kind (host_frameevents scene counts the frames in which they do)."""
    s = new(frame_events_scene_stereo, frames=200)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.sv(0, "spawn", 4, TWOBOX, 190, 128, 0)
    s.sv(ENTER, "ps", "gun", BOX)
    s.cl(20, "set cl_stereo 1")
    s.cl(30, "host_frameevents scene")
    s.cl(100, "host_frameevents")
    s.never.append("host_frameevents error")
    # (order a 0: this scene has no beam or casing, which the position check of the other scene needs)
    s.prints.append("host_frameevents order a 0 b 1 eyes pairs 70 same 70")  # each of the 70 frames of the interval
    return s


@scene
def frame_events_scene_unrecorded() -> Scene:
    """A scene in which no module has a SceneAssembling or SceneAssembled call records no source of its entries: a
    registrant of upstream's own (host_frameevents late) adds a module's registrant with a SceneAssembled call in a
    scene's first event; in that scene it finds the entries with no kind, number, part or owner, and hides one, which
    the renderer does not get; in the scenes after it finds them all."""
    s = new(frame_events_scene_unrecorded, frames=200)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.sv(0, "spawn", 4, TWOBOX, 190, 128, 0)
    s.cl(30, "host_frameevents late")
    s.cl(100, "host_frameevents")
    s.never.append("host_frameevents error")
    s.prints.append(
        "host_frameevents late scenes 70 first count 3 kinds 0 zero 3 later count 3 kinds 3 hidden 70 "
        "rendered 70 wrong 0"
    )
    return s


# ---- entity pose data (client/kppose.c; host_pose: host/posetest.c) ----


def pose_line(
    scenes: int, *, added: int | None = None, posed: int = 0, refused: int = 0, eyes: int = 0, wrong: int = 0
) -> str:
    """host_pose's summary of an interval: the registrant was called at `scenes` SceneAssembled events (`eyes` of them a
    second eye's), added a pose in each (`added`, the scenes by default), made `posed` entries follow a pose, had
    `refused` calls that must be refused refused, found `wrong` calls that did not do what they must, and the calls
    from outside the scene events (the command's own and the registrant's in each FrameDrawn) were all refused
    (outside 0)."""
    return (
        f"host_pose scenes {scenes} eyes {eyes} added {scenes if added is None else added} posed {posed} "
        f"refused {refused} wrong {wrong} outside 0"
    )


@scene
def pose_server_entity() -> Scene:
    """A posed server entity: the registrant host_pose registers adds a pose of two pieces in every scene and makes the
    first server entity follow it from its first piece. The renderer gets the scene's poses before each frame and the
    entity's anim carries the reference (the hash covers both)."""
    s = new(pose_server_entity, frames=400)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.cl(150, "host_pose one")
    s.cl(200, "host_pose")
    s.cl(300, "host_pose")
    s.never.append("host_pose usage")
    s.prints += [pose_line(50, posed=50), pose_line(100, posed=100)]
    return s


@scene
def pose_shared() -> Scene:
    """One pose shared by two entries: both server entities follow the pose added in the scene, one from its first
    piece and the other from its second; the renderer gets one pose and two references."""
    s = new(pose_shared, frames=300)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.sv(0, "spawn", 4, BOX, 190, 128, 0)
    s.cl(150, "host_pose shared")
    s.cl(200, "host_pose")
    s.prints.append(pose_line(50, posed=100))
    return s


@scene
def pose_refusals() -> Scene:
    """Calls that must be refused: outside the scene events (the command's own calls, with no registrant and with one,
    and the registrant's in each FrameDrawn) and, in each scene, with arguments the header does not allow (no pose, a
    bad size, no pieces, too many pieces, no piece array, a flag that is not defined, an entry, pose or first piece
    that is not there: 12 calls). Each is refused, and the valid poses beside them are taken: one added in
    SceneAssembling and one in SceneAssembled, so two a scene."""
    s = new(pose_refusals, frames=300)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.cl(20, "host_pose")  # (before any registrant: the calls from the command alone)
    s.cl(150, "host_pose bad")
    s.cl(200, "host_pose")
    s.never.append("host_pose usage")
    s.prints += [pose_line(0), pose_line(50, added=100, posed=50, refused=600)]
    return s


@scene
def pose_paused() -> Scene:
    """A paused game resends: while it is paused no scene is built, and the renderer is given the last scene's poses
    again before each frame it draws (the hash covers them); the registrant is not called until the game goes on."""
    s = new(pose_paused, frames=400)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.cl(150, "host_pose one")
    s.cl(200, "host_pose")
    s.cl(210, "pause")
    s.cl(211, "host_pose")
    s.cl(260, "host_pose")
    s.cl(270, "pause")
    s.cl(271, "host_pose")
    s.cl(320, "host_pose")
    s.prints += [
        pose_line(50, posed=50),
        pose_line(10, posed=10),  # the pause comes in the 11th frame: no scene in it
        pose_line(0),
        pose_line(1, posed=1),
        pose_line(49, posed=49),
    ]
    return s


@scene
def pose_stereo() -> Scene:
    """A stereo frame has two scenes and the registrant poses each, here with a lighting origin: each eye's scene has
    its pose and its reference."""
    s = new(pose_stereo, frames=200)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.cl(20, "set cl_stereo 1")
    s.cl(30, "host_pose light")
    s.cl(100, "host_pose")
    s.prints.append(pose_line(140, posed=140, eyes=70))  # each of the 70 frames of the interval, one scene per eye
    return s


@scene
def pose_anim_zero() -> Scene:
    """An entry set back to anim 0 is unposed: the registrant poses the first server entity and sets its anim back to 0
    in the same call; the renderer's list has the entity with no pose reference."""
    s = new(pose_anim_zero, frames=300)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.cl(150, "host_pose unpose")
    s.cl(200, "host_pose")
    s.prints.append(pose_line(50, posed=50))
    return s


@scene
def pose_no_slot() -> Scene:
    """KP_SceneEntityPose is refused while the renderer has no SetEntityPoses: the pose is added, the entity follows
    none and keeps its animation request, and the renderer is given no poses."""
    s = new(pose_no_slot, frames=300)
    s.sv(0, "model", BOX)
    s.sv(0, "spawn", 3, BOX, 160, 40, 0)
    s.cl(140, "host_pose noslot")
    s.cl(150, "host_pose one")
    s.cl(200, "host_pose")
    s.never.append("host_pose usage")
    s.prints.append(pose_line(50, refused=50))
    return s


@scene
def frame_events_hud() -> Scene:
    """The client's HudDrawing event: the two observers of host_frameevents each draw a fill in it, B's before the
    status display (which has a picture at the same place) and A's after it, though A is registered first. It is called
    once for each frame that draws the game: also while the game is paused and with the console open over it; with
    cl_stereo on, once for each eye. FrameDrawn, in the same intervals, comes once in each frame, with cl_stereo too."""
    s = new(frame_events_hud, frames=520)
    s.sv(ENTER, "cs", "statusbar", 0, "xl 4 yt 0 picn /pics/gen_icon.tga")
    s.cl(30, "host_frameevents draw")
    s.cl(100, "host_frameevents")
    s.cl(110, "pause")
    s.cl(111, "host_frameevents")
    s.cl(160, "host_frameevents")
    s.cl(170, "toggleconsole")
    s.cl(171, "host_frameevents")
    s.cl(220, "host_frameevents")
    s.cl(230, "toggleconsole")
    s.cl(232, "host_frameevents")
    s.cl(280, "host_frameevents")
    s.cl(290, "set cl_stereo 1")
    s.cl(291, "host_frameevents")
    s.cl(340, "host_frameevents")
    s.cl(350, "pause")
    s.cl(351, "host_frameevents")
    s.cl(400, "host_frameevents")
    s.cl(410, "set cl_stereo 0")
    s.cl(411, "host_frameevents")
    s.cl(460, "host_frameevents")
    # one line for each print above: the interval since the print before it. The HUD is drawn in every frame (once
    # for each eye with cl_stereo), the scenes in the frames not paused; closing the console unpauses a single-player
    # game, so the game runs again for the stereo intervals
    on, paused = KPF_ACTIVE, KPF_ACTIVE | KPF_PAUSED
    s.prints += [
        events_line(70, 70, 70, on, 1, drawn=70),
        events_line(10, 10, 11, paused, 1, drawn=11),  # the pause comes in the 11th frame
        events_line(0, 0, 49, paused, 1, drawn=49),  # paused: no scene, and the HUD is drawn
        events_line(0, 0, 11, paused, 1, drawn=11),  # the console opens
        events_line(0, 0, 49, paused, 1, drawn=49),  # the console over the paused game
        events_line(2, 2, 12, paused, 1, drawn=12),  # the console closes, which unpauses the game
        events_line(48, 48, 48, on, 1, drawn=48),
        events_line(12, 12, 12, on, 1, drawn=11, eyes=1),  # cl_stereo 1 comes in the last frame: two scenes in it
        events_line(98, 98, 98, on, 1, drawn=49, eyes=49),  # stereo: two scenes and two HUD calls a frame
        events_line(20, 20, 22, paused, 1, drawn=11, eyes=11),  # paused in the 11th frame
        events_line(0, 0, 98, paused, 1, drawn=49, eyes=49),  # stereo and paused: the HUD of both eyes, no scene
        events_line(0, 0, 21, paused, 1, drawn=11, eyes=10),  # cl_stereo 0 comes in the 11th frame
        events_line(0, 0, 49, paused, 1, drawn=49),
    ]
    return s


@scene
def casings_pause() -> Scene:
    """The casings through a pause: the view weapon's eject events throw casings as in casings_eject; the game is paused
    while they are in the air and cl_casinglist shows the same counts before and during the pause; after the pause
    the ejections go on."""
    s = new(casings_pause, frames=480)
    s.home_files[BOX_FRAMES] = "event frame 0.5 eject\nevent frame 2.5 eject\n"
    s.home_files[BOX_EJECT] = EJECT_FILE
    s.cl(20, "set cl_casingseed 7")
    s.sv(0, "model", BOX)
    s.sv(ENTER, "ps", "gun", BOX)
    s.sv(ENTER, "ps", "part", 0, BOX)
    for k in range(40):
        s.sv(ENTER + 2 + k, "ps", "gunframe", k % 4)
    s.cl(300, "cl_casinglist")
    s.cl(300, "pause")
    s.cl(360, "cl_casinglist")
    s.cl(361, "pause")
    s.cl(430, "cl_casinglist")
    held = [
        f"{BOX_EJECT}: model {CUBE}, port 8 -4 0, 10 ejected, 10 live",
        casing_counts(events=10, ejected=10, expired=0, impacts=11, rests=1),
    ]
    # after the pause the ejections go on (14 events, 4 casings expired). The paused time does not count: no casing
    # expired during it, and the dropped-steps counter stays 0
    s.prints += [
        *held,
        f"{BOX_EJECT}: model {CUBE}, port 8 -4 0, 14 ejected, 10 live",
        casing_counts(events=14, ejected=14, expired=4, impacts=20, rests=2),
    ]
    return s


@scene
def casings_pause_demo() -> Scene:
    """The casings through a paused demo: a recording made as in casings_pause is played back, paused while casings are
    in the air, and resumed; cl_casinglist before, during and after the pause. The client's clock runs on through a
    demo's pause and is set back after it, and the casings must neither jump nor stand still then. developer is set
    so that the screen stays on through the demo's start and scenes are built."""
    s = new(casings_pause_demo, frames=640)
    s.localtwin = False  # a demo recorded in the session: record writes a .kpnp over KPNP, and demomap plays a .dm2
    s.home_files[BOX_FRAMES] = "event frame 0.5 eject\nevent frame 2.5 eject\n"
    s.home_files[BOX_EJECT] = EJECT_FILE
    s.cl(20, "set cl_casingseed 7")
    s.cl(30, "set cl_demowait 1")
    s.cl(31, "set developer 1")
    s.sv(0, "model", BOX)
    s.sv(ENTER, "ps", "gun", BOX)
    s.sv(ENTER, "ps", "part", 0, BOX)
    for k in range(40):
        s.sv(ENTER + 2 + k, "ps", "gunframe", k % 4)
    s.cl(60, "record cp")
    s.cl(260, "stop")
    s.cl(270, "demomap cp.dm2")
    s.cl(400, "cl_casinglist")
    s.cl(400, "set paused 1")
    s.cl(460, "cl_casinglist")
    s.cl(461, "set paused 0")
    s.cl(480, "cl_casinglist")
    s.cl(560, "cl_casinglist")
    # the first pair of lines prints at 400 and again at 460 (nothing moved in the pause); then the pairs of 480 and 560
    s.prints += [
        f"{BOX_EJECT}: model {CUBE}, port 8 -4 0, 4 ejected, 4 live",
        casing_counts(events=4, ejected=4, expired=0, impacts=1, rests=0),
        f"{BOX_EJECT}: model {CUBE}, port 8 -4 0, 5 ejected, 5 live",
        casing_counts(events=5, ejected=5, expired=0, impacts=1, rests=0),
        f"{BOX_EJECT}: model {CUBE}, port 8 -4 0, 8 ejected, 8 live",
        casing_counts(events=8, ejected=8, expired=0, impacts=4, rests=0),
    ]
    return s


# ---- the screen layers (client/kpscreen.c; host_layer: host/screenlayers.c) ----


def layer_line(calls: str, draws: tuple[int, int], top: str, depth: int, pointer: int) -> str:
    """host_layer's summary of an interval: the calls the layers a and b got, how many times each drew, the layer on
    top (- for neither), the stack's depth (the menus included) and the top's pointer mode (0 the game's, 1 the
    system's, 2 the layer's own); the last screen drawn was 640 by 480 at scale 1"""
    return (
        f"host_layer [{calls} ] draws {draws[0]} {draws[1]} top {top} depth {depth} pointer {pointer} "
        "screen 640x480 scale 1"
    )


@scene
def screen_layers_key_event() -> Scene:
    """The input log's events of a screen layer: the console command's push of a layer is an input.layer event; a
    letter typed while the layer has the keys is an input.key event that does not name it (key=char); the layer declines
    Escape, and the press's event names the key, the layer asked and its answer, the main menu opened over the layer and
    the stack after; the release goes to no layer."""
    s = new(screen_layers_key_event, frames=200)
    con(
        s,
        140,
        "host_layer add",
        "host_layer push a system",
        "host_lastevent input.layer",
        "host_keydown a",
        "host_lastevent input.key",
        "host_keyup a",
        "host_layer decline esc",
        "host_keydown esc",
        "host_lastevent input.key",
        "host_keyup esc",
        "host_lastevent input.key",
    )
    s.prints += [
        (
            "host_lastevent input.layer call=push handle=1 flags=system result=1 dest=game stack=none "
            "steps=+layer#1:system dest_after=menu stack_after=layer#1:system"
        ),
        (
            "host_lastevent input.key key=char down=1 repeat=0 route=layer dest=menu stack=layer#1:system "
            "steps=layer#1:system/took"
        ),
        (
            "host_lastevent input.key key=ESC down=1 repeat=0 route=escape.mainmenu dest=menu stack=layer#1:system "
            "steps=layer#1:system/declined,+main#3 stack_after=main#3,layer#1:system"
        ),
        "host_lastevent input.key key=ESC down=0 route=escape.release dest=menu stack=main#3,layer#1:system",
    ]
    return s


@scene
def screen_layers() -> Scene:
    """Two layers registered by host_layer, a and b, on the menu stack in a game. The top layer gets the keys, the
    typed characters and the mouse, and draws; a key it holds is cancelled when another layer is pushed over it and
    its release goes to nobody; F5 goes to the layer on top and runs no binding; Escape pops b, which pops itself on
    it, and a is on top again. The main menu pushed over a pauses the game, F5 runs its binding there, and Escape
    brings a back and the game on; b pushed over a (a drawn too) gets the keys alone, and a draws alone again once b
    is popped; the console clears the stack. A removed layer leaves without LayerPopped; a key held when the focus
    goes is cancelled; a layer removed cannot be pushed; the disconnect clears the stack."""
    s = new(screen_layers, frames=260)
    s.cl(30, 'bind F5 "set f5ran 1"')
    s.cl(31, "set f5ran 0")
    s.cl(140, "host_layer add")
    con(
        s,
        150,
        "host_layer push a system",
        "host_menu",
        "host_key k",
        "host_char hi",
        "host_layer mouse 4 -2 100 50",
        "host_keydown x",
        "host_layer push b own",
        "host_keyup x",
        "host_layer mouse 3 1 40 20",
        "host_key f5",
        "f5ran",
        "host_key esc",
        "host_layer",
    )
    con(
        s,
        170,
        "menu_main",
        "host_menu",
        "host_key k",
        "host_key f5",
        "f5ran",
        "host_key esc",
        "paused",
        "host_menu",
        "host_layer",
    )
    con(
        s,
        180,
        "host_layer push b system over",
        "host_layer",
        "host_key k",
        "host_layer",
        "host_layer pop b",
        "host_layer",
    )
    con(
        s,
        190,
        "toggleconsole",
        "host_menu",
        "toggleconsole",
        "host_layer push a own",
        "host_layer remove a",
        "host_menu",
        "host_layer push b system",
        "host_keydown y",
        "host_layer focus",
        "host_keyup y",
        "host_layer pop b",
        "host_layer push a system",
        "host_layer push b system",
        "disconnect",
        "host_menu",
        "host_layer",
    )
    s.prints += [
        "host_menu depth 1 keys menu",
        '"f5ran" is "0"',  # F5 went to b
        # a draws until b is pushed and again once b is popped
        layer_line(
            " a:press k a:release k a:char h a:char i a:mouse 4,-2,100,50 a:press x a:cancel x b:mouse 3,1,40,20"
            " b:press F5 b:release F5 b:press ESC b:cancel ESC b:popped",
            (7, 5),
            "a",
            1,
            1,
        ),
        "host_menu depth 2 keys menu",
        '"f5ran" is "1"',  # F5 ran its binding under the main menu
        '"paused" is "0"',
        layer_line("", (11, 0), "a", 1, 1),  # a draws, except while the main menu is over it
        # b over a: both draw in each frame, a in its frames until b is pushed and in the push's own
        layer_line("", (3, 1), "b", 2, 1),
        layer_line(" b:press k b:release k", (2, 2), "b", 2, 1),
        layer_line(" b:popped", (2, 1), "a", 1, 1),  # b is popped before its frame's draw
        "host_menu depth 0 keys console",
        "host_menu depth 0 keys game",
        # a draws until the console, and once more in its frame before it is removed; b until it is popped, and
        # again in the frame before the disconnect
        layer_line(" a:popped b:press y b:cancel y b:popped refused b:popped", (6, 5), "-", 0, 0),
    ]
    return s


@scene
def screen_layers_keys() -> Scene:
    """A module's layer on top takes or declines keys. A key it takes reaches no binding and none of the engine's extras
    (an arrow command, the unbound line) and is not counted for BUTTON_ANY. A key it declines behaves as with no layer:
    its binding runs, the arrow command and the extras happen, its auto-repeat is dropped, it is counted, and the layer
    gets no release; a declined Escape opens the main menu over the layer, and the next Escape closes it."""
    s = new(screen_layers_keys, frames=300)
    s.cl(30, "set cl_sendarrows 1")
    s.cl(31, "set f6ran 0")
    s.cl(32, 'bind F6 "set f6ran 1"')
    s.cl(33, "set f7n 0")
    s.cl(34, 'alias f7step "set f7n 1; alias f7step f7two"')
    s.cl(35, 'alias f7two "set f7n 2"')
    s.cl(36, "bind f7 f7step")
    con(
        s,
        140,
        "host_layer add",
        "host_layer push a system",
        "host_layer",
        # taken: no arrow command, no unbound line
        "host_key l_arrow",
        "host_key aux2",
        "host_layer",
        # declined F6: its binding runs; the layer sees the press and no release
        "host_layer decline f6",
        "host_key f6",
        "f6ran",
        "host_layer",
        # declined up arrow: the arrow command is sent
        "host_layer decline u_arrow",
        "host_key u_arrow",
        "host_layer",
        # declined F7: the binding runs once, the repeat is dropped
        "host_layer decline f7",
        "host_keydown f7",
        "host_keydown f7",
        "host_keyup f7",
        "f7n",
        "host_layer",
        # declined Escape: the main menu opens over the layer, and Escape closes it
        "host_layer decline esc",
        "host_key esc",
        "host_menu",
        "host_key esc",
        "host_menu",
        "host_layer",
        # BUTTON_ANY: two taken keys are not counted, a declined one is
        "host_layer decline f6",
        "host_keydown x",
        "host_keydown y",
        "host_anykey taken",
        "host_keyup x",
        "host_keyup y",
        "host_keydown f6",
        "host_anykey declined",
        "host_keyup f6",
        "host_anykey released",
    )
    s.prints += [
        layer_line("", (1, 0), "a", 1, 1),
        # taken: the layer sees the presses and releases, and nothing else does
        layer_line(" a:press L_ARROW a:release L_ARROW a:press AUX2 a:release AUX2", (3, 0), "a", 1, 1),
        # declined: the binding runs and the layer holds nothing, so no release
        '"f6ran" is "1"',
        layer_line(" a:press F6", (4, 0), "a", 1, 1),
        layer_line(" a:press U_ARROW", (3, 0), "a", 1, 1),
        'Unknown command "uparrow"',
        '"f7n" is "1"',
        layer_line(" a:press F7 a:press F7.1", (6, 0), "a", 1, 1),
        "host_menu depth 2 keys menu",
        "host_menu depth 1 keys menu",
        layer_line(" a:press ESC", (4, 0), "a", 1, 1),
        "host_anykey taken 0",
        "host_anykey declined 1",
        "host_anykey released 0",
    ]
    s.never += [
        'Unknown command "leftarrow"',
        "AUX2 is unbound",
        '"f7n" is "2"',
        "host_anykey taken 1",
        "host_anykey declined 2",
        "host_anykey released 1",
    ]
    return s


def cinematic_file(frames: int) -> bytes:
    """a cinematic of 8 by 8 pixels with no sound: the header, a counts table that gives every pixel one bit (the
    values 0 and 1), then FRAMES frames (the first with a grey palette) and the end marker"""
    out = struct.pack("<5i", 8, 8, 0, 0, 0) + bytes([1, 1] + [0] * 254) * 256
    for i in range(frames):
        pixels = struct.pack("<I", 64) + bytes([0x0F << (i % 2) * 4] * 8)
        palette = bytes(c for g in range(256) for c in (g, g, g)) if i == 0 else b""
        out += struct.pack("<i", 1 if i == 0 else 0) + palette + struct.pack("<i", len(pixels)) + pixels
    return out + struct.pack("<i", 2)


@scene
def screen_layers_cinematic() -> Scene:
    """A cinematic plays and a layer is pushed over it: the cinematic goes on (its frame number goes up) while the layer
    is on top and draws, and it goes on after the layer is popped. The main menu pauses it, and so does the console."""
    s = new(screen_layers_cinematic, frames=420)
    s.home_files["video/gen.cin"] = cinematic_file(200)
    s.sv(12, "changemap", "gen.cin")
    s.cl(100, "host_layer add")
    con(s, 150, "host_layer cinematic", "host_layer push a system", "host_layer")
    con(s, 200, "host_layer cinematic", "host_layer", "host_layer pop a", "host_layer")
    con(s, 250, "host_layer cinematic", "menu_main", "host_layer")
    con(s, 300, "host_layer cinematic", "toggleconsole")
    con(s, 350, "host_layer cinematic", "toggleconsole")
    con(s, 400, "host_layer cinematic")
    # the frame number goes up from 6 to 13 under the layer (drawn in each of the 49 frames) and to 20 after it; it
    # stays at 20 under the main menu and the console, then goes on
    s.prints += [
        "host_layer cinematic playing frame 6",
        "host_layer cinematic playing frame 13",
        "host_layer [ ] draws 49 0 top a depth 1 pointer 1 screen 640x480 scale 1",
        "host_layer cinematic playing frame 20",
        "host_layer cinematic playing frame 26",
    ]
    s.never += ["host_layer cinematic off"]
    return s


@scene
def screen_layers_game() -> Scene:
    """A module's layer pushed in game mode (KP_LAYER_GAME) while the game has the keys. The keys go to it first and the
    mouse, the characters and the pause stay the game's. A key it takes reaches no binding and no arrow command; a key
    it declines runs its binding; a declined Escape does what the game does, which opens the main menu over the layer.
    A layer that takes input pushed over it gets the keys, and the game has them again once it is popped. The console
    and the disconnect: the console leaves the layer, the disconnect removes it."""
    s = new(screen_layers_game, frames=300)
    s.cl(30, "set cl_sendarrows 1")
    s.cl(31, "set f6ran 0")
    s.cl(32, 'bind F6 "set f6ran 1"')
    con(
        s,
        140,
        "host_layer add",
        "host_layer push a game",
        "host_keydest",
        "paused",
        # taken: no arrow command; the mouse and the characters are the game's
        "host_key d_arrow",
        "host_layer mouse 4 -2 100 50",
        "host_char hi",
        "host_layer",
        # declined F6: its binding runs; the layer sees the press and no release
        "host_layer decline f6",
        "host_key f6",
        "f6ran",
        "host_layer",
        # a layer that takes input over it: it gets the keys, and the game again when it is popped
        "host_layer decline none",
        "host_layer push b system",
        "host_menu",
        "host_key k",
        "host_layer",
        "host_layer pop b",
        "host_menu",
        "host_layer",
        # the console leaves the layer on the stack
        "toggleconsole",
        "host_menu",
        "toggleconsole",
        "host_menu",
        # declined Escape: the main menu opens over the layer, and Escape closes it
        "host_layer decline esc",
        "host_key esc",
        "host_menu",
        "host_key esc",
        "host_menu",
        "host_layer",
        # the disconnect removes every layer
        "disconnect",
        "host_menu",
        "host_layer",
    )
    s.prints += [
        "host_keydest game",
        '"paused" is "0"',
        # taken: the layer sees the press and the release; it sees no mouse and no character
        layer_line(" a:press D_ARROW a:release D_ARROW", (6, 0), "a", 1, 0),
        '"f6ran" is "1"',
        layer_line(" a:press F6", (4, 0), "a", 1, 0),
        # b over a: the keys go to b, a draws as well, and the game has the keys again once b is popped
        "host_menu depth 2 keys menu",
        layer_line(" b:press k b:release k", (5, 3), "b", 2, 1),
        "host_menu depth 1 keys game",
        layer_line(" b:popped", (3, 1), "a", 1, 0),
        "host_menu depth 1 keys console",
        "host_menu depth 2 keys menu",
        layer_line(" a:press ESC", (10, 0), "a", 1, 0),
        "host_menu depth 0 keys game",
        layer_line(" a:popped", (1, 0), "-", 0, 0),
    ]
    s.never += ['Unknown command "downarrow"', "a:mouse", "a:char", "b:mouse"]
    return s


@scene
def screen_layers_game_band() -> Scene:
    """Two game-mode layers, a under b, and a key that b declines: the key is offered to a, which takes it and holds it,
    and the binding does not run. A game-mode layer pushed or popped cancels no key, the release goes to the layer that
    took the press, and a layer that leaves the stack gets its key cancelled. When both decline, the binding runs."""
    s = new(screen_layers_game_band, frames=300)
    s.cl(31, "set f6ran 0")
    s.cl(32, 'bind F6 "set f6ran 1"')
    con(
        s,
        140,
        "host_layer add",
        "host_layer push a game",
        "host_layer push b game",
        "host_layer decline f6 b",
        # b declines, a takes the press and its release: F6's binding does not run
        "host_key f6",
        "f6ran",
        "host_layer",
        # a holds F6 while b is popped and pushed again: nothing is cancelled, and a gets the release
        "host_layer pop b",
        "host_keydown f6",
        "host_layer push b game",
        "host_keyup f6",
        "host_layer",
        # both decline: the binding runs, and nobody holds the key
        "host_layer decline f6",
        "host_key f6",
        "f6ran",
        "host_layer",
        # a holds F6 and leaves the stack: its key is cancelled before it is popped, and the release goes to nobody
        "host_layer decline none",
        "host_layer decline f6 b",
        "host_keydown f6",
        "host_layer pop a",
        "host_keyup f6",
        "host_layer",
    )
    s.prints += [
        '"f6ran" is "0"',
        layer_line(" b:press F6 a:press F6 a:release F6", (5, 4), "b", 2, 0),
        layer_line(" b:popped a:press F6 a:release F6", (5, 3), "b", 2, 0),
        '"f6ran" is "1"',
        layer_line(" b:press F6 a:press F6", (4, 4), "b", 2, 0),
        layer_line(" b:press F6 a:press F6 a:cancel F6 a:popped", (4, 6), "b", 1, 0),
    ]
    s.never += ["b:release", "b:cancel"]
    return s


@scene
def screen_layers_game_cinematic() -> Scene:
    """A cinematic plays and a layer is pushed over it in game mode: the cinematic goes on (its frame number goes up)
    while the layer is on the stack and draws over it, as a layer that takes input does not pause it either. A menu
    over the layer pauses it, and it goes on when the menu is closed."""
    s = new(screen_layers_game_cinematic, frames=420)
    s.home_files["video/gen.cin"] = cinematic_file(200)
    s.sv(12, "changemap", "gen.cin")
    s.cl(100, "host_layer add")
    con(s, 150, "host_layer cinematic", "host_layer push a game", "host_layer")
    con(s, 200, "host_layer cinematic", "host_layer")
    con(s, 250, "host_layer cinematic", "menu_main", "host_layer")
    con(s, 300, "host_layer cinematic", "host_key esc", "host_menu")
    con(s, 350, "host_layer cinematic", "host_layer")
    con(s, 400, "host_layer cinematic")
    # the frame number goes up from 6 to 13 under the layer (drawn in each of the 49 frames) and to 20 by the main menu,
    # stays at 20 under the menu, and goes on after the menu is closed
    s.prints += [
        "host_layer cinematic playing frame 6",
        "host_layer cinematic playing frame 13",
        "host_layer [ ] draws 49 0 top a depth 1 pointer 0 screen 640x480 scale 1",
        "host_layer cinematic playing frame 20",
        "host_menu depth 1 keys game",
        "host_layer cinematic playing frame 26",
        "host_layer cinematic playing frame 33",
    ]
    s.never += ["host_layer cinematic off"]
    return s


@scene
def screen_layers_escape_release() -> Scene:
    """A game-mode layer takes Escape and keeps it held, and messagemode (a server's text may run it) moves the keys to
    the chat prompt before Escape is released: the release still reaches the layer, whatever key_dest is by then."""
    s = new(screen_layers_escape_release, frames=240)
    con(
        s,
        140,
        "host_layer add",
        "host_layer push a game",
        "host_layer keep esc",
        "host_keydown esc",
        "messagemode",
        "host_keydest",
        "host_keyup esc",
        "host_layer",
    )
    s.prints += [
        "host_keydest message",
        layer_line(" a:press ESC a:release ESC", (6, 0), "a", 1, 0),
    ]
    s.never += ["a:cancel ESC", "host_menu depth 1"]
    return s


# ---- the lines modules add to the Options menu and Customize Controls (client/kpscreen.h; host_menuline) ----


@scene
def menu_options_entry() -> Scene:
    """Three lines a module adds to the Options menu, one of 24 characters, after one empty line below "go to console":
    Enter on the first pushes layer a over the menu, which is drawn under it, and Escape (a pops itself) brings the menu
    back; the second pushes b with the layer's own pointer. An entry removed while the menu is open stays on its screen
    and does nothing when chosen. Escape closes the menu."""
    s = new(menu_options_entry, frames=300)
    con(
        s,
        140,
        "host_layer add",
        'host_menuline entry "my features" a system',
        'host_menuline entry "second panel" b own',
        'host_menuline entry "a long line of 24 chars!" a system',
        "host_menuline",
        "menu_options",
        "host_key u_arrow u_arrow u_arrow",
        "host_key enter",
        "host_menu",
        "host_layer",
        "host_key esc",
        "host_menu",
        "host_layer",
        "host_key d_arrow enter",
        "host_menu",
        "host_layer",
        "host_key esc",
        "host_layer",
        "host_menuline remove entry 1",
        "host_menuline",
        "host_key enter",
        "host_menu",
        "host_layer",
        "host_key esc",
        "host_menu",
    )
    s.prints += [
        'host_menuline entry "my features" entry "second panel" entry "a long line of 24 chars!"',
        "host_menu depth 2 keys menu",  # a over the options menu, drawn in its two frames
        layer_line("", (2, 0), "a", 2, 1),
        "host_menu depth 1 keys menu",
        layer_line(" a:press ESC a:cancel ESC a:popped", (1, 0), "-", 1, 0),
        layer_line("", (0, 2), "b", 2, 2),  # b with its own pointer
        layer_line(" b:press ESC b:cancel ESC b:popped", (0, 1), "-", 1, 0),
        'host_menuline entry "my features" entry "a long line of 24 chars!"',
        layer_line("", (0, 0), "-", 1, 0),  # the removed entry chosen: nothing is pushed
        "host_menu depth 0 keys game",
    ]
    s.never += ["refused"]
    return s


@scene
def menu_options_entry_declined() -> Scene:
    """A module's layer, pushed over a game, declines Escape: the main menu opens over it. The options menu opened from
    there and its entry chosen, the layer is popped from under the menus and pushed over the options menu, which stays;
    it takes Escape this time and pops itself, and the menus close with Escape."""
    s = new(menu_options_entry_declined, frames=300)
    con(
        s,
        140,
        "host_layer add",
        'host_menuline entry "my features" a system',
        "host_layer push a system",
        "host_layer decline esc",
        "host_key esc",
        "host_menu",
        "menu_options",
        "host_menu",
        "host_key u_arrow enter",
        "host_menu",
        "host_layer",
        "host_layer decline none",
        "host_key esc",
        "host_menu",
        "host_layer",
        "paused",
        "host_key esc",
        "host_menu",
        "host_key esc",
        "host_menu",
    )
    s.prints += [
        '"paused" is "1"',  # the game stays paused while the layer is over the options menu
        "host_menu depth 2 keys menu",  # the main menu over the layer that declined Escape
        "host_menu depth 3 keys menu",  # the options menu over the main menu
        # the layer is popped from under the menus (once) and pushed over the options menu
        layer_line(" a:press ESC a:popped", (4, 0), "a", 3, 1),
        "host_menu depth 2 keys menu",
        layer_line(" a:press ESC a:cancel ESC a:popped", (2, 0), "-", 2, 0),
        "host_menu depth 1 keys menu",
        "host_menu depth 0 keys game",
    ]
    return s


@scene
def menu_options_entry_gamedir() -> Scene:
    """The options menu with the game folder changed (as when playing a mod) and three module lines of 24 characters:
    the three lines of the note about unsaved changes are below the last line, which is chosen, and the layer it opens
    is drawn over the menu and the note."""
    s = new(menu_options_entry_gamedir, frames=300)
    con(
        s,
        140,
        "host_layer add",
        'host_menuline entry "abcdefghijklmnopqrstuvwx" a system',
        'host_menuline entry "ABCDEFGHIJKLMNOPQRSTUVWX" b own',
        'host_menuline entry "0123456789 0123456789 01" a system',
        "host_menuline gamedir",
        "menu_options",
        "host_key u_arrow",
        "host_menu",
        "host_key enter",
        "host_menu",
        "host_layer",
    )
    s.prints += [
        "host_menu depth 1 keys menu",
        "host_menu depth 2 keys menu",  # the layer over the options menu, which is drawn under it with the note
        layer_line("", (2, 0), "a", 2, 1),
    ]
    return s


@scene
def menu_keys_module() -> Scene:
    """Two lines a module adds to Customize Controls, after one empty line below the last of upstream's: a key bound to
    each as to upstream's lines (the new key replaces the old ones, Backspace clears them), one command held down (its
    key's release sends the - command). A line removed while the menu is open binds and clears nothing."""
    s = new(menu_keys_module, frames=300)
    con(
        s,
        140,
        'host_menuline control "vote yes" host_ctl_x',
        'host_menuline control "zoom" +host_ctl_y',
        "host_menuline",
        "menu_keys",
        "host_key u_arrow",
        "host_key enter",
        "host_key x",
        "bind x",
        "host_key u_arrow",
        "host_key enter",
        "host_key y",
        "bind y",
        "bind w host_ctl_x",
        "host_key enter",
        "host_key z",
        "bind y",
        "bind w",
        "bind z",
        "host_key d_arrow b_space",
        "bind x",
        "host_key enter",  # the key for the held-down command bound again, through the menu
        "host_key x",
        "bind x",
        "host_menuline remove control 0",
        "host_key u_arrow enter",
        "host_key q",
        "bind q",
        "host_key b_space",
        "bind z",
        "host_key esc",
        "bind v +host_ctl_y",
        "host_key v",
        "host_key x",
    )
    s.prints += [
        'host_menuline control "vote yes" host_ctl_x control "zoom" +host_ctl_y',
        '"x" = "+host_ctl_y"',
        '"y" = "host_ctl_x"',
        '"y" = ""',  # a new key for a line replaces both keys it had (y and w)
        '"w" = ""',
        '"z" = "host_ctl_x"',
        '"x" = ""',  # Backspace on the second line
        '"x" = "+host_ctl_y"',  # bound again, through the menu
        '"q" is not bound',  # the first line was removed: Enter and a key bind nothing
        "+host_ctl_y",  # the key held down runs the command, and its release the - command
        "-host_ctl_y",
    ]
    # the line removed: Backspace clears nothing, and the key bound to its command stays bound
    s.never += ['"q" = "', '"z" = ""', '"z" is not bound']
    return s


@scene
def menu_keys_module_shrunk() -> Scene:
    """Customize Controls opened with six lines a module adds and closed with the cursor on the last, the lines removed,
    and opened again with Backspace in the same batch of commands, before the menu is drawn: the cursor is on a line
    that is there."""
    s = new(menu_keys_module_shrunk, frames=300)
    con(
        s,
        140,
        'host_menuline control "abcdefghijklmnopqrstuvwx" host_ctl_x',
        'host_menuline control "ABCDEFGHIJKLMNOPQRSTUVWX" +host_ctl_y',
        'host_menuline control "0123456789 0123456789 01" host_ctl_a',
        'host_menuline control "a long line of 24 chars!" host_ctl_b',
        'host_menuline control "zzzzzzzzzzzzzzzzzzzzzzzz" host_ctl_c',
        'host_menuline control "WWWWWWWWWWWWWWWWWWWWWWWW" host_ctl_d',
        "menu_keys",
        "host_key u_arrow",
        "host_menu",
        "host_key esc",
        "host_menuline remove control 0",
        "host_menuline remove control 1",
        "host_menuline remove control 2",
        "host_menuline remove control 3",
        "host_menuline remove control 4",
        "host_menuline remove control 5",
        "menu_keys; host_key b_space",
        "host_menu",
        "host_key esc",
        "host_menu",
    )
    s.prints += ["host_menu depth 1 keys menu", "host_menu depth 0 keys game"]
    return s


@scene
def menu_keys_module_gamedir() -> Scene:
    """Customize Controls with the game folder changed and six lines of 24 characters a module adds: they end at the
    row that was the note's, so the note stands to their left in lines of 30 characters. A key is bound to the last."""
    s = new(menu_keys_module_gamedir, frames=300)
    con(
        s,
        140,
        'host_menuline control "abcdefghijklmnopqrstuvwx" host_ctl_x',
        'host_menuline control "ABCDEFGHIJKLMNOPQRSTUVWX" +host_ctl_y',
        'host_menuline control "0123456789 0123456789 01" host_ctl_a',
        'host_menuline control "a long line of 24 chars!" host_ctl_b',
        'host_menuline control "zzzzzzzzzzzzzzzzzzzzzzzz" host_ctl_c',
        'host_menuline control "WWWWWWWWWWWWWWWWWWWWWWWW" host_ctl_d',
        "host_menuline gamedir",
        "menu_keys",
        "host_key u_arrow",
        "host_key enter",
        "host_key p",
        "bind p",
    )
    s.prints += ['"p" = "host_ctl_d"']
    return s


# The lines a module adds to Customize Controls, as the host registers them (tests/host/screenlayers.c). At 640x480
# upstream's 44 lines, one empty line and a module's lines are rows 0 to 44 + N, and 52 rows fit above the status bar:
# the menu scrolls with 8 lines or more. The cursor is on row 0 when the menu opens; rows 27, 33 and 44 are empty.
KEYS_CTL = ["host_ctl_x"] + [f"host_ctl_{c}" for c in "abcdefghijklmno"]


def keys_controls(n: int, *, wide: bool = False) -> list[str]:
    """N lines a module adds, with labels of 24 characters when WIDE"""
    labels = [f"line {i + 1:02} " + chr(97 + i) * 18 if wide else f"line {i + 1:02}" for i in range(n)]
    return [f'host_menuline control "{label[:24]}" {KEYS_CTL[i]}' for i, label in enumerate(labels)]


def keys_bind(key: str) -> list[str]:
    """Enter on the line under the cursor, KEY chosen for it, and what KEY is bound to"""
    return ["host_key enter", f"host_key {key}", f"bind {key}"]


@scene
def menu_keys_scroll() -> Scene:
    """Customize Controls with 16 lines a module adds, more than fit above its status bar: it scrolls. Page Down takes
    the cursor a screen on, to the last lines (the window ends there, with a ^ and no v), Page Up and Home to the first
    line, End to the last; one step of the mouse wheel from the second line moves the window by three, so that the ^
    and the v are both in the picture. A key is bound to the line under the cursor after each move."""
    s = new(menu_keys_scroll, frames=300)
    con(
        s,
        140,
        *keys_controls(16),
        "menu_keys",
        "host_key pgdn",
        *keys_bind("q"),  # row 51
        "host_key pgup",
        *keys_bind("r"),  # row 0
        "host_key end",
        *keys_bind("t"),  # row 60
        "host_key home d_arrow",
        *keys_bind("u"),  # row 1
        "host_key mwheel_d",
        *keys_bind("i"),  # row 4, the window from row 3
        "host_menu",
    )
    s.prints += [
        '"q" = "host_ctl_f"',
        '"r" = "+attack"',
        '"t" = "host_ctl_o"',
        '"u" = "+forward"',
        '"i" = "+right"',
        "host_menu depth 1 keys menu",
    ]
    return s


@scene
def menu_keys_scroll_keys() -> Scene:
    """The keys that move Customize Controls' window, with 16 lines a module adds: the mouse wheel by three lines, and
    a step that ends on an empty row (27, 33 and 44) goes on in its direction; the keypad's End, Home, Page Down and
    Page Up as the other keys; the same keys in one batch and on consecutive frames give the same line; a scrolling
    key while a key is chosen for a line is bound as any other and the cursor stays. A key is bound to the line under
    the cursor after each."""
    s = new(menu_keys_scroll_keys, frames=300)
    con(
        s,
        140,
        *keys_controls(16),
        "menu_keys",
        "host_key " + " ".join(["mwheel_d"] * 8),  # row 24
        "host_key mwheel_d",  # 27 is empty: row 28
        *keys_bind("b"),
        "host_key " + " ".join(["mwheel_d"] * 2 + ["d_arrow"] * 2),  # row 36
        "host_key mwheel_u",  # 33 is empty: row 32
        *keys_bind("g"),
        "host_key " + " ".join(["mwheel_d"] * 3),  # row 41
        "host_key mwheel_d",  # 44 is empty: row 45
        *keys_bind("j"),
        "host_key d_arrow d_arrow",
        "host_key mwheel_u",  # 44 is empty, going up: row 43
        *keys_bind("k"),
        "host_key home mwheel_d mwheel_d pgdn",  # 0, 6, 57 in one batch
        *keys_bind("l"),
        "host_key home",
        "host_key mwheel_d",
        "host_key mwheel_d",
        "host_key pgdn",  # the same on consecutive frames
        *keys_bind("m"),
        "host_key enter",
        "host_key pgdn",  # bound to the line, the cursor stays
        "bind pgdn",
        *keys_bind("h"),
        "host_key kp_end",
        *keys_bind("n"),  # row 60
        "host_key kp_home",
        *keys_bind("o"),  # row 0
        "host_key kp_pgdn",
        *keys_bind("p"),  # row 51
        "host_key kp_pgup",
        *keys_bind("v"),  # row 0
    )
    s.prints += [
        '"b" = "key1"',
        '"g" = "messagemode2"',
        '"j" = "host_ctl_x"',
        '"k" = "use flamethrower"',
        '"l" = "host_ctl_l"',
        '"m" = "host_ctl_l"',
        '"pgdn" = "host_ctl_l"',  # the line the cursor is on, which Page Down did not move
        '"h" = "host_ctl_l"',
        '"n" = "host_ctl_o"',
        '"o" = "+attack"',
        '"p" = "host_ctl_f"',
        '"v" = "+attack"',
    ]
    return s


@scene
def menu_keys_scroll_removed() -> Scene:
    """Customize Controls with 8 lines a module adds, one more than fit: Up from the first line goes to the last and
    Down from the last to the first, the window following. The cursor on the last line, the menu is closed, the lines
    removed but the first, and the menu opened again: it fits, from its top and with no ^ or v, and the cursor is on the
    module's line."""
    s = new(menu_keys_scroll_removed, frames=300)
    con(
        s,
        140,
        *keys_controls(8),
        "menu_keys",
        "host_key u_arrow",
        *keys_bind("q"),  # row 52, the last line
        "host_key d_arrow",
        *keys_bind("r"),  # row 0 again
        "host_key end",
        "host_key esc",
        *(f"host_menuline remove control {i}" for i in range(1, 8)),
        "menu_keys",
        *keys_bind("s"),  # the cursor is on the line that is left
        "host_menu",
    )
    s.prints += ['"q" = "host_ctl_g"', '"r" = "+attack"', '"s" = "host_ctl_x"', "host_menu depth 1 keys menu"]
    return s


@scene
def menu_keys_scroll_gamedir() -> Scene:
    """Customize Controls with the game folder changed and 16 lines of 24 characters a module adds: the note stands to
    their left, in the same place at the top of the list and when the window is moved to the end of it. A key is bound
    to the last line."""
    s = new(menu_keys_scroll_gamedir, frames=300)
    con(
        s,
        140,
        *keys_controls(16, wide=True),
        "host_menuline gamedir",
        "menu_keys",
    )
    s.cl(200, "host_key end")
    con(s, 210, *keys_bind("p"))
    s.prints += ['"p" = "host_ctl_o"']
    return s


@scene
def menu_keys_fits() -> Scene:
    """Customize Controls with 7 lines a module adds, as many as fit above its status bar: it does not scroll. Page
    Down, End and the mouse wheel do nothing (the cursor stays on the first line, which a key is then bound to), and
    there is no ^ or v."""
    s = new(menu_keys_fits, frames=300)
    con(
        s,
        140,
        *keys_controls(7),
        "menu_keys",
        "host_key pgdn end mwheel_d kp_end",
        *keys_bind("q"),
    )
    s.prints += ['"q" = "+attack"']
    return s


# ---- temporary entities and muzzle flashes (client/cl_tent.c, cl_fx.c) ----

# The type numbers of game/q_shared.h's temp_event_t, and what each event writes after its type: b byte, s short,
# p position (three words), d direction (an index of the normal table, one word), a angle in degrees. Written here by
# hand, not read from the decoder's table (qcommon/msg_tent.c), so that a table that disagrees with the message fails
# the scenes.
TE = {
    "GUNSHOT": 0, "GUNSHOT_VISIBLE": 1, "BLOOD": 2, "BLASTER": 3, "RAILTRAIL": 4, "SHOTGUN": 5, "EXPLOSION1": 6,
    "EXPLOSION2": 7, "ROCKET_EXPLOSION": 8, "GRENADE_EXPLOSION": 9, "METAL_SPARKS": 10, "SPARKS": 11, "SPLASH": 12,
    "BUBBLETRAIL": 13, "SCREEN_SPARKS": 14, "SHIELD_SPARKS": 15, "BULLET_SPARKS": 16, "LASER_SPARKS": 17,
    "PARASITE_ATTACK": 18, "ROCKET_EXPLOSION_WATER": 19, "GRENADE_EXPLOSION_WATER": 20, "MEDIC_CABLE_ATTACK": 21,
    "BFG_EXPLOSION": 22, "BFG_BIGEXPLOSION": 23, "BOSSTPORT": 24, "BFG_LASER": 25, "GRAPPLE_CABLE": 26,
    "WELDING_SPARKS": 27, "GREENBLOOD": 28, "BLUEHYPERBLASTER": 29, "PLASMA_EXPLOSION": 30, "TUNNEL_SPARKS": 31,
    "SFXFIRE": 32, "SFXSMOKE": 33, "SFXFIREGO": 34, "SNOW": 37, "RAIN": 38, "BLOOD_DRIP": 40, "BLOOD_SPLAT": 41,
    "BLOOD_POOL": 42, "SURFACE_SPRITE_ENTITY": 43, "BURN_TO_A_CRISP": 44, "CONCUSSION_EXPLOSION": 45,
    "CONCUSSION_EXPLOSION_WATER": 46, "EXPLOSION1B": 47, "IMPACT": 48, "EXPLOSION1C": 49, "SFXSTEAM": 50,
    "SFXSMOKE2": 51, "IMPACT_CONCUSSION": 52, "ART_BURN": 53, "FOG_BRUSH": 54, "GIBS": 55,
    "CONCUSSION_EXPLOSION_BIG": 56, "SFXFIRET": 58,
}  # fmt: skip
IMPACTS = (
    "GUNSHOT", "GUNSHOT_VISIBLE", "SPARKS", "BULLET_SPARKS", "IMPACT", "IMPACT_CONCUSSION", "SCREEN_SPARKS",
    "SHIELD_SPARKS", "SHOTGUN", "METAL_SPARKS", "BLASTER", "BLUEHYPERBLASTER", "GREENBLOOD", "BLOOD_POOL",
)  # fmt: skip
EXPLOSIONS = (
    "EXPLOSION2", "ROCKET_EXPLOSION", "ROCKET_EXPLOSION_WATER", "GRENADE_EXPLOSION", "GRENADE_EXPLOSION_WATER",
    "PLASMA_EXPLOSION", "BFG_EXPLOSION", "BFG_BIGEXPLOSION", "BOSSTPORT",
)  # fmt: skip
TE_LAYOUT = {
    **dict.fromkeys(IMPACTS, "bpd"),  # position, direction
    # count, position, direction, kind
    **dict.fromkeys(("SPLASH", "LASER_SPARKS", "WELDING_SPARKS", "TUNNEL_SPARKS"), "bbpdb"),
    **dict.fromkeys((*EXPLOSIONS, "BURN_TO_A_CRISP"), "bp"),  # a position only
    **dict.fromkeys(("EXPLOSION1", "EXPLOSION1B", "EXPLOSION1C"), "bpdbb"),  # position, direction, count, size
    **dict.fromkeys(("CONCUSSION_EXPLOSION", "CONCUSSION_EXPLOSION_WATER", "CONCUSSION_EXPLOSION_BIG"), "bpdb"),
    "BLOOD": "bpb",
    "GIBS": "bpdbbbb",
    "RAILTRAIL": "bppd",
    "BUBBLETRAIL": "bpp",
    "BFG_LASER": "bpp",
    **dict.fromkeys(("PARASITE_ATTACK", "MEDIC_CABLE_ATTACK"), "bspp"),  # entity, start, end
    "GRAPPLE_CABLE": "bsppp",  # entity, start, end, offset
    "SNOW": "bpssss",  # position, count, spread x, spread y, height
    "RAIN": "bpsssss",  # position, count, spread x, spread y, height, kind
    **dict.fromkeys(("SFXFIRE", "SFXFIRET", "SFXSMOKE"), "bpbb"),
    "SFXFIREGO": "bpb",
    "SFXSMOKE2": "bppbbbb",
    "SFXSTEAM": "bpdbbbbb",
    "SURFACE_SPRITE_ENTITY": "bbbbpaa",  # id, width, height, position, two angles
    "ART_BURN": "bpsbbbb",
    "FOG_BRUSH": "bpp",
    "BLOOD_DRIP": "b",
    "BLOOD_SPLAT": "b",
}  # fmt: skip
UP, DOWN = 5, 84  # the indices of (0, 0, 1) and (0, 0, -1) in the normal table (client/anorms.h)
MZ_BLASTER, MZ_MACHINEGUN, MZ_SHOTGUN, MZ_CHAINGUN1, MZ_CHAINGUN2, MZ_CHAINGUN3, MZ_RAILGUN, MZ_ROCKET = range(8)
MZ_GRENADE, MZ_LOGIN, MZ_LOGOUT, MZ_RESPAWN, MZ_BFG, MZ_SSHOTGUN, MZ_HYPERBLASTER, MZ_ITEMRESPAWN = range(8, 16)
MZ_IONRIPPER, MZ_BLUEHYPERBLASTER, MZ_PHALANX, MZ_PISTOL, MZ_BLACKJACK_SWING, MZ_BLACKJACK_HIT = range(16, 22)
MZ_SPISTOL, MZ_PISTOL_DAMAGE_MOD, MZ_CROWBAR_SWING, MZ_CROWBAR_HIT, MZ_BARMACHINEGUN, MZ_BARMACHINEGUN2 = range(22, 28)
MZ_SILENCED = 128


def te(s: Scene, frame: int, name: str, *values: float, target: str = "all") -> None:
    """a temporary entity, to every client unless target names others: the values are those of the layout of its
    type, in order"""
    layout = TE_LAYOUT[name]
    if len(values) != sum(3 if c == "p" else 1 for c in layout[1:]):
        msg = f"{name} writes {layout[1:]}, not {len(values)} words"
        raise ValueError(msg)
    s.sv(frame, "te", target, layout, TE[name], *values)


def flare(s: Scene, frame: int, x: float = 120, y: float = 128) -> None:
    """an event that makes sprites, so that the random draws of the sound-only events before it show in the
    hashes"""
    te(s, frame, "SFXFIRE", x, y, 30, 2, 0)


def mflash(s: Scene, frame: int, kind: int, ent: int, weapon: int, *, target: str = "all") -> None:
    s.sv(frame, "mflash", target, kind, ent, weapon)


@scene
def tent_impacts() -> Scene:
    """The 14 temporary entities of a position and a direction (bullet impacts, sparks, blaster hits, blood),
    each with the direction up and the direction down; the metal sparks five more times, for their random sound;
    every frame ends with a fire, which makes sprites."""
    s = new(tent_impacts, frames=450)
    for k, name in enumerate(IMPACTS):
        f = ENTER + 1 + k
        te(s, f, name, 100 + 6 * k, 90, 40, UP)
        te(s, f, name, 100 + 6 * k, 170, 3, DOWN)
        flare(s, f)
    for k in range(5):
        te(s, ENTER + 16 + k, "METAL_SPARKS", 140 + 5 * k, 128, 60, UP + k)
        flare(s, ENTER + 16 + k)
    return s


@scene
def tent_splash() -> Scene:
    """Splashes of every kind (0 to 7, and 9, which the client treats as colour 0), the laser, welding and
    tunnel sparks, and blood."""
    s = new(tent_splash, frames=450)
    for k, kind in enumerate((0, 1, 2, 3, 4, 5, 6, 7, 9)):
        te(s, ENTER + 1 + k, "SPLASH", 6, 128, 120, 30, UP, kind)
        flare(s, ENTER + 1 + k)
    for k, name in enumerate(("LASER_SPARKS", "WELDING_SPARKS", "TUNNEL_SPARKS")):
        te(s, ENTER + 11 + k, name, 8, 130 + 8 * k, 100, 50, UP, k + 1)
        flare(s, ENTER + 11 + k)
    for k in range(3):
        te(s, ENTER + 15 + k, "BLOOD", 120, 90 + 20 * k, 50, 4 + 4 * k)
        flare(s, ENTER + 15 + k)
    return s


@scene
def tent_explosions() -> Scene:
    """The ten explosions of a position only (the boss teleport among them), the burn to a crisp once a frame
    after the client is in the game, and the three explosions of a count and a size with a count of 10 and one
    over the limit of 30, three sizes, and both directions."""
    s = new(tent_explosions, frames=700)
    for k, name in enumerate(EXPLOSIONS):
        te(s, ENTER + 1 + k, name, 90 + 12 * k, 128, 40)
    for k in range(3):
        te(s, ENTER + 12 + k, "BURN_TO_A_CRISP", 100 + 20 * k, 128, 30)
    f = ENTER + 16
    for name in ("EXPLOSION1", "EXPLOSION1B", "EXPLOSION1C"):
        for cnt in (10, 40):
            for size, d in ((0, UP), (50, DOWN), (150, UP)):
                te(s, f, name, 128, 128, 50, d, cnt, size)
                f += 1
    return s


@scene
def tent_concussion() -> Scene:
    """The three concussion explosions with the view near (under 128 units), far with a clear line to the point
    (the flare sprite is made), and far with the floor between the view and the point (the trace hits and no
    flare is made)."""
    s = new(tent_concussion, frames=450)
    s.sv(ENTER, "ps", "origin", 40, 128, 40)
    f = ENTER + 1
    for name in ("CONCUSSION_EXPLOSION", "CONCUSSION_EXPLOSION_WATER", "CONCUSSION_EXPLOSION_BIG"):
        te(s, f, name, 60, 128, 40, UP, 10)  # near
        te(s, f + 1, name, 200, 128, 60, UP, 40)  # far, clear
        te(s, f + 2, name, 200, 128, -80, UP, 12)  # far, under the floor
        f += 3
    return s


@scene
def tent_weather() -> Scene:
    """Rain and snow with small counts and wide spreads, over the floor and past its edge (the trace down hits
    nothing, so no drop is made)."""
    s = new(tent_weather, frames=450)
    for k in range(3):
        te(s, ENTER + 1 + k, "RAIN", 120 + 30 * k, 128, 100, 30, 32, 32, 64, 1 + k)
        te(s, ENTER + 5 + k, "SNOW", 120 + 30 * k, 128, 100, 30, 32, 32, 64)
    te(s, ENTER + 4, "RAIN", 700, 128, 100, 30, 32, 32, 64, 1)
    flare(s, ENTER + 4)
    te(s, ENTER + 8, "SNOW", 700, 128, 100, 30, 32, 32, 64)
    flare(s, ENTER + 8)
    return s


@scene
def tent_spread_zero() -> Scene:
    """Rain and snow from clouds with no width, no depth, or neither (a spread of 0 across, along, or both): the drops
    fall on the cloud's line or point."""
    s = new(tent_spread_zero, frames=450)
    for k, (sx, sy) in enumerate(((0, 32), (32, 0), (0, 0))):
        te(s, ENTER + 1 + k, "SNOW", 120 + 30 * k, 128, 100, 20, sx, sy, 64)
        te(s, ENTER + 4 + k, "RAIN", 120 + 30 * k, 128, 100, 20, sx, sy, 64, 1)
    flare(s, ENTER + 7)
    return s


@scene
def tent_counts() -> Scene:
    """Rain and snow of 1000 drops (the most the original game sends) and of 1500, and steam of 100 steps of 10 puffs
    (its most) and of 120 steps of 12: the larger counts are cut to the game's most."""
    s = new(tent_counts, frames=450)
    for k, cnt in enumerate((1000, 1500)):
        te(s, ENTER + 1 + k, "SNOW", 128, 128, 100, cnt, 64, 64, 64)
        te(s, ENTER + 3 + k, "RAIN", 128, 128, 100, cnt, 64, 64, 64, 1)
    for k, (n, puffs) in enumerate(((100, 10), (120, 12))):
        te(s, ENTER + 5 + k, "SFXSTEAM", 120, 128, 30, UP, n, puffs, 2, 3, 5)
    flare(s, ENTER + 7)
    return s


@scene
def tent_sustain_full() -> Scene:
    """33 art burns and a burn to a crisp in one frame, then one more art burn in the next: the client keeps 32 of
    these lights at a time, so the last two of the first frame are dropped."""
    s = new(tent_sustain_full, frames=450)
    for k in range(33):
        te(s, ENTER + 1, "ART_BURN", 40 + 6 * k, 128, 40, 80, 128, 128, 200, 127)
    te(s, ENTER + 1, "BURN_TO_A_CRISP", 120, 128, 30)
    te(s, ENTER + 2, "ART_BURN", 120, 128, 40, 80, 128, 128, 200, 127)
    flare(s, ENTER + 2)
    return s


@scene
def tent_sprites() -> Scene:
    """The temporary entities that make sprites directly: fire, hot fire and smoke with no delay and with one,
    the second smoke with a zero and a non-zero second position, the fire that goes out, steam, the surface
    sprites (five ids), a fog brush, the art burn once a frame, gibs and the blood drip and splat."""
    s = new(tent_sprites, frames=700)
    f = ENTER + 1
    for name in ("SFXFIRE", "SFXFIRET", "SFXSMOKE"):
        for tt in (0, 25):
            te(s, f, name, 120, 90 + 15 * (f - ENTER), 20, 3, tt)
            f += 1
    for dir2 in ((0, 0, 0), (30, 40, 50)):
        te(s, f, "SFXSMOKE2", 120, 128, 30, *dir2, 3, 40, 2, 10)
        f += 1
    te(s, f, "SFXFIREGO", 120, 128, 20, 30)
    f += 1
    for n, k in ((0, 2), (2, 2), (4, 4)):
        te(s, f, "SFXSTEAM", 120, 128, 30, UP, n, k, 20, 30, 5)
        f += 1
    for ident in (0, 1, 2, 5, 7):
        te(s, f, "SURFACE_SPRITE_ENTITY", ident, 16, 16, 120, 128 + 4 * ident, 50, 0, 90)
        f += 1
    te(s, f, "FOG_BRUSH", 120, 128, 50, 0.5, 0, 0)
    f += 1
    for k in range(3):
        te(s, f + k, "ART_BURN", 100 + 20 * k, 128, 40, 80, 128, 128, 200, 127)
    f += 3
    for r in (0, 16):
        te(s, f, "GIBS", 120, 128, 40, UP, 4, 2, r, 5)
        f += 1
    te(s, f, "BLOOD_DRIP")
    te(s, f, "BLOOD_SPLAT")
    flare(s, f)
    return s


@scene
def tent_parental() -> Scene:
    """With the parental lock on, the surface sprites 0 and 5 and the gibs (the branches the lock changes)."""
    s = new(tent_parental, frames=450)
    s.home_files["config.cfg"] = "set cl_parental_lock 1\n"  # run before the client makes it write protected
    s.cl(5, "cl_parental_lock")
    s.prints.append('"cl_parental_lock" is "1"')
    for k, ident in enumerate((0, 5)):
        te(s, ENTER + 1 + k, "SURFACE_SPRITE_ENTITY", ident, 16, 16, 120, 128, 50, 0, 90)
    te(s, ENTER + 3, "GIBS", 120, 128, 40, UP, 4, 2, 16, 5)
    flare(s, ENTER + 3)
    return s


@scene
def tent_beams() -> Scene:
    """Beams (the parasite, the medic cable, the grapple cable with an offset), the same entity twice, 33 entities in
    one frame (the client registers no beam model, so a beam is never drawn, every slot counts as free and the list
    never overflows), 33 lasers (the list holds 32: the last is dropped without a word), the rail trail and the bubble
    trail."""
    s = new(tent_beams, frames=700)
    te(s, ENTER + 1, "PARASITE_ATTACK", 5, 40, 40, 40, 200, 100, 80)
    te(s, ENTER + 1, "MEDIC_CABLE_ATTACK", 6, 40, 60, 40, 200, 120, 80)
    te(s, ENTER + 2, "GRAPPLE_CABLE", 7, 40, 80, 40, 200, 140, 80, 4, 4, 4)
    te(s, ENTER + 3, "PARASITE_ATTACK", 5, 40, 40, 40, 200, 100, 120)  # the same entity: it replaces its beam
    for k in range(33):
        te(s, ENTER + 5, "PARASITE_ATTACK", 20 + k, 30, 20 + 5 * k, 30, 220, 20 + 5 * k, 90)
    for k in range(33):
        te(s, ENTER + 9, "BFG_LASER", 30, 20 + 5 * k, 100, 220, 20 + 5 * k, 100)
    te(s, ENTER + 12, "RAILTRAIL", 40, 40, 50, 220, 200, 50, UP)
    te(s, ENTER + 13, "BUBBLETRAIL", 40, 220, 20, 220, 40, 20)
    return s


@scene
def tent_explosion_recycle() -> Scene:
    """49 explosions in five frames, inside the life of one: the oldest explosion slot is taken again."""
    s = new(tent_explosion_recycle, frames=450)
    for k in range(49):
        te(s, ENTER + 1 + k // 10, "EXPLOSION2", 60 + 3 * k, 60 + 2 * k, 40)
    return s


@scene
def tent_reliable_order() -> Scene:
    """Two explosions in one server frame, one sent reliably to the client (it arrives ahead of the frame) and
    one not (after it): their start times differ."""
    s = new(tent_reliable_order, frames=450)
    te(s, ENTER + 1, "EXPLOSION2", 100, 90, 40, target="unicast_r")
    te(s, ENTER + 1, "EXPLOSION2", 140, 150, 40, target="unicast")
    return s


@scene
def mflash_player() -> Scene:
    """The muzzle flash of a player (svc_muzzleflash) with every weapon the client knows and some it does not
    (the light only), loud and silenced, each frame ending with a fire."""
    s = new(mflash_player, frames=700)
    known = (
        MZ_BLACKJACK_SWING, MZ_CROWBAR_SWING, MZ_BLACKJACK_HIT, MZ_CROWBAR_HIT, MZ_SPISTOL, MZ_PISTOL,
        MZ_PISTOL_DAMAGE_MOD, MZ_BLASTER, MZ_BLUEHYPERBLASTER, MZ_HYPERBLASTER, MZ_MACHINEGUN, MZ_SHOTGUN, MZ_SSHOTGUN,
        MZ_CHAINGUN1, MZ_CHAINGUN2, MZ_CHAINGUN3, MZ_BARMACHINEGUN, MZ_BARMACHINEGUN2, MZ_RAILGUN, MZ_ROCKET,
        MZ_GRENADE, MZ_LOGIN, MZ_LOGOUT, MZ_RESPAWN, MZ_ITEMRESPAWN, MZ_BFG, MZ_IONRIPPER, MZ_PHALANX,
    )  # fmt: skip
    for k, weapon in enumerate(known):
        f = ENTER + 1 + k
        mflash(s, f, 1, 1, weapon)
        flare(s, f)
    for k, weapon in enumerate((MZ_PISTOL, MZ_MACHINEGUN, MZ_SHOTGUN, MZ_BARMACHINEGUN)):
        f = ENTER + 1 + len(known) + k
        mflash(s, f, 1, 1, weapon | MZ_SILENCED)
        flare(s, f)
    return s


@scene
def mflash_monster_rail() -> Scene:
    """The monster flash (svc_muzzleflash2), svc_muzzleflash3's ricochet sound (its kind 1) six times, and the rail
    colour: its kind 2 sets the colour of the rail trails and railgun flashes after it, so a colour, a rail trail,
    another colour, a railgun flash and a rail trail."""
    s = new(mflash_monster_rail, frames=700)
    for k in range(3):
        mflash(s, ENTER + 1 + k, 2, 3 + k, 10 + k)
        flare(s, ENTER + 1 + k)
    for k in range(6):
        mflash(s, ENTER + 4 + k, 3, 3 + k, 1)
        flare(s, ENTER + 4 + k)
    f = ENTER + 11
    mflash(s, f, 3, 913, 2)  # the colour 912
    te(s, f, "RAILTRAIL", 40, 40, 50, 220, 200, 50, UP)
    mflash(s, f + 1, 3, 201, 2)  # the colour 200
    mflash(s, f + 1, 1, 1, MZ_RAILGUN)
    te(s, f + 1, "RAILTRAIL", 40, 60, 50, 220, 220, 50, UP)
    return s


# ---- the asset sources assembled again at a module's request (qcommon/kpassets.h) ----

# the host's memory source (tests/loaders/assets.c) in front of the folders, supplying x.txt: "hello"
MEM_HELLO = "mem~x.txt~L~hello|src~0"
HELLO_LOOK = "host_look x.txt=5:2cf24dba"
# the host's memory source supplying a model file the server names
MEM_MODEL = "mem~models/gen/hsonly.md2~L~data|src~0"
# the host's memory source supplying a map of the map's name, which is not the map's file
MEM_OTHER_MAP = f"mem~maps/{MAP}.bsp~L~another|src~0"
# the host's memory source passing the map's own file on (made from the asset the sources after it have)
MEM_SAME_MAP = f"read~maps/{MAP}.bsp~L~maps/{MAP}.bsp|src~0"
# the host's memory source with the map's name whose load fails: the file is as good as hidden
MEM_HIDDEN_MAP = f"mem~maps/{MAP}.bsp~L~x~bad=zero|src~0"


@scene
def reassemble_mid_map() -> Scene:
    """The list of asset sources is assembled again while the map is in play (the host's source supplies a file it did
    not before): the call returns 1, the file is there, the world is registered again before the next frame and the
    game goes on."""
    s = new(reassemble_mid_map, frames=300)
    s.cl(100, "host_regs")
    s.cl(120, f"host_assets {MEM_HELLO}")
    s.cl(121, "host_reassemble")
    s.cl(122, "host_look x.txt")
    s.cl(200, "host_regs")
    s.cl(201, "host_state")
    s.prints += ["host_regs 1", "host_reassemble 1", HELLO_LOOK, "host_regs 2", "host_state client 4 server 2"]
    return s


@scene
def reassemble_map_mismatch() -> Scene:
    """The list is assembled again with a source that supplies another file under the map's name: the map's file no
    longer has the server's checksum, so the client's next registration ends the connection with the connection's
    message, and the server this program runs stops, as after any error."""
    s = new(reassemble_map_mismatch, frames=300)
    s.cl(100, f"host_assets {MEM_OTHER_MAP}")
    s.cl(101, "host_reassemble")
    s.cl(150, "host_state")
    s.prints += [
        "host_reassemble 1",
        "ERROR: Local map version differs from server: -642894682 != '1188982516'",
        "host_state client 1 server 0",
    ]
    return s


@scene
def reassemble_hud() -> Scene:
    """A reassembly asked for from HudDrawing, while the frame is drawn, is refused: the call returns 0 with its
    line, and nothing is reloaded."""
    s = new(reassemble_hud, frames=300)
    s.cl(100, f"host_assets {MEM_HELLO}")
    s.cl(101, "host_hudreassemble")
    s.cl(200, "host_regs")
    s.prints += [
        "asset sources: a reassembly is refused while a frame is being drawn",
        "host_hudreassemble 0",
        "host_regs 1",
    ]
    return s


@scene
def reassemble_handshake() -> Scene:
    """The list is assembled again when the client is connected and has not begun its precache: the call returns 1,
    the file the host's source supplies is there for the precache, and the map is loaded once."""
    s = new(reassemble_handshake, frames=300)
    s.sv(0, "model", "models/gen/hsonly.md2")
    s.cl(2, f"host_assets {MEM_MODEL}")
    s.cl(3, "host_state")
    s.cl(3, "host_reassemble")
    s.cl(250, "host_regs")
    s.cl(250, "host_look models/gen/hsonly.md2")
    s.prints += [
        "host_state client 3 server 2",
        "host_reassemble 1",
        "host_regs 1",
        "host_look models/gen/hsonly.md2=4:3a6eb079",
    ]
    return s


@scene
def console_while_loading() -> Scene:
    """Lines typed in the console while the level loads wait for the game: up to four, each answered once after the
    client enters; a fifth prints that it was not sent, and an empty line and a + word take no slot. A command line
    that was not typed (as a bind or a config file gives it) is refused as before. Later typing in the game goes out
    at once."""
    s = new(console_while_loading, frames=300)
    s.cl(3, "host_state")
    s.cl(3, "host_key enter")
    s.cl(3, 'host_char "+kpcheckplus"')
    s.cl(3, "host_key enter")
    for word in ("one", "two", "three", "four", "five"):
        s.cl(3, f'host_char "kpcheck held {word}"')
        s.cl(3, "host_key enter")
    s.cl(3, "kpcheck fromconfig")
    s.cl(100, "toggleconsole")
    s.cl(101, 'host_char "kpcheck plain word"')
    s.cl(101, "host_key enter")
    s.prints += [
        "host_state client 3 server 2",
        'Unknown command "+kpcheckplus"',
        'Unknown command "kpcheck"',
        'Still loading: "kpcheck held five" not sent',
    ]
    s.once += [
        "check name=[kpcheck] args=[held one]",
        "check name=[kpcheck] args=[held two]",
        "check name=[kpcheck] args=[held three]",
        "check name=[kpcheck] args=[held four]",
        "check name=[kpcheck] args=[plain word]",
    ]
    s.never += ["args=[held five]", "args=[fromconfig]"]
    return s


@scene
def reassemble_handshake_portal() -> Scene:
    """The list is assembled again when the client is connected and has not begun its precache, on a listen server with
    an area portal open (the far room's entity is in the frames): the client's load of the map keeps the server's map,
    so the portal stays as it was, and the map's file in the new list, the same bytes, passes the check of the
    registration that follows."""
    s = new(reassemble_handshake_portal, frames=300)
    s.localtwin = False  # protocol 32's handshake (its precache step), which a KPNP connection has not
    s.sv(0, "spawn", 3, BOX, 384, 128, 0)
    s.sv(0, "spawn", 4, TWOBOX, 160, 128, 0)
    s.sv(0, "portal", 1, "open")
    s.cl(2, f"host_assets {MEM_SAME_MAP}")
    s.cl(3, "host_reassemble")
    s.cl(250, "host_regs")
    s.cl(250, "host_state")
    s.prints += ["host_reassemble 1", "host_regs 1", "host_state client 4 server 2"]
    return s


@scene
def reassemble_handshake_map_mismatch() -> Scene:
    """The list is assembled again at the handshake of a listen game with a source that supplies another file under the
    map's name. The client's load of the map keeps the server's map, so the load itself passes; the check of the file in
    the new list, which the registration makes, ends the connection, and the server this program runs stops too."""
    s = new(reassemble_handshake_map_mismatch, frames=300)
    s.localtwin = False  # protocol 32's handshake (its precache step), which a KPNP connection has not
    s.sv(0, "portal", 1, "open")
    s.cl(2, f"host_assets {MEM_OTHER_MAP}")
    s.cl(3, "host_reassemble")
    s.cl(150, "host_state")
    s.prints += [
        "host_reassemble 1",
        "ERROR: Local map version differs from server: -642894682 != '1188982516'",
        "host_state client 1 server 0",
    ]
    return s


@scene
def reassemble_map_hidden() -> Scene:
    """The list is assembled again with a source that hides the map's file (the source has the name and cannot load it):
    the file is missing, which the check of the registration counts as a mismatch, so the connection ends with the same
    message and the server this program runs stops."""
    s = new(reassemble_map_hidden, frames=300)
    s.cl(100, f"host_assets {MEM_HIDDEN_MAP}")
    s.cl(101, "host_reassemble")
    s.cl(150, "host_state")
    s.prints += [
        "host_reassemble 1",
        "ERROR: Local map version differs from server: 0 != '1188982516'",
        "host_state client 1 server 0",
    ]
    return s


# ---- the client over KPNP (needs a build with the KPNP library) ----
# Each scene runs with two client slots, deathmatch, sv_kpnp 1 and cl_kpnp 1 (play.py), and fails unless the client's
# log holds a kpkt line, that is, unless the connection really was KPNP. Unless a scene says otherwise it is played
# again over protocol 32 (cl_kpnp 0, the same settings) and the two logs are compared with kpnp.rules.

KPNP_FIRST = 4  # the first entity number a KPNP scene uses (1 and 2 are the client slots, 3 the map's door)


def new_kpnp(f: Callable[[], Scene], frames: int = FRAMES, *, twin: bool = True) -> Scene:
    """a KPNP scene described by the function's docstring. twin=False for a scene in which the KPNP client and the
    protocol 32 client are meant to differ. The client must still be in the game near the end of the scene: a
    connection the client closes early leaves kpkt lines and would pass."""
    s = new(f, frames)
    s.kpnp, s.twin = True, twin
    s.cl(frames - 5, "host_state")
    s.prints.append("host_state client 4 server 2")
    return s


def over_kpnp(original: Callable[[], Scene], *, in_game: bool = True) -> Callable[[], Scene]:
    """the scene `original` played over KPNP, with its protocol 32 twin: the same lines and the same prints, a hash file
    of its own. in_game: the client is in the game at the end, as new_kpnp asks (false for a scene that disconnects)"""

    def played() -> Scene:
        s = original()
        s.doc = f"Over KPNP, with its protocol 32 twin, the scene {original.__name__}: {s.doc}"
        s.kpnp, s.twin = True, True
        if in_game:
            s.cl(s.frames - 5, "host_state")
            s.prints.append("host_state client 4 server 2")
        return s

    played.__name__ = "kpnp_" + original.__name__
    return played


# a server's console text runs on a KPNP connection as on protocol 32: the scenes of protocol 32's stuffed text again
scene(over_kpnp(stuff_bind))
scene(over_kpnp(stuff_bind_restore, in_game=False))
scene(over_kpnp(exec_downloaded))
scene(over_kpnp(exec_server_files))
scene(over_kpnp(stuff_crash_refused))


@scene
def kpnp_stuff_refused() -> Scene:
    """Over KPNP, with its protocol 32 twin, the scene stuff_refused: the client refuses every setting and command a
    server's text may not use, says what it refused, and sends no password. The player reads the cvars two server
    frames apart: asked closer together, the server's answers to the two it does not know (gamedir, stuffedinfo) come
    in one frame over KPNP, whose commands reach it a frame sooner, and in two over protocol 32."""
    s = new_kpnp(kpnp_stuff_refused)
    stuff_refused_lines(s, (150, 170, 190))
    return s


@scene
def kpnp_stuff_kpnp_refused() -> Scene:
    """Over KPNP, with its protocol 32 twin: the server sends the client `set cl_kpnp 7` and `cl_kpnp 7`, and the client
    refuses both by name and keeps the value it started with (1 over KPNP, 0 in the twin), as in stuff_kpnp_refused."""
    s = new_kpnp(kpnp_stuff_kpnp_refused)
    kpnp_refused_lines(s, "1")
    return s


@scene
def kpnp_entities() -> Scene:
    """Entities over KPNP: one spawned with the map and one in the game, one that moves, turns and animates, a model and
    a skin that change, one that fades and grows, one removed and spawned again under its number, model parts that
    change, and one whose directional lights change."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_entities, frames=300)
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    s.sv(0, "spawn", k + 1, ANIM, 220, 60, 0)
    s.sv(5, "glide", k, 0, 8, 0, 0, 0, 0, 18)
    s.sv(8, "set", k + 1, "effects", EF_ANIM_ALL)
    for f in range(1, 9):
        s.sv(8 + f, "set", k + 1, "frame", f % 8)
    s.sv(10, "spawn", k + 2, TWOBOX, 200, 160, 0)
    s.sv(11, "glide", k + 2, 0, 0, 0, 0, 15, 0, 20)
    s.sv(12, "spawn", k + 3, CUBE, 180, 200, 8)
    s.sv(14, "set", k + 2, "skin", 1)
    s.sv(15, "set", k + 2, "model", BALL)
    for f in range(1, 7):
        s.sv(15 + f, "set", k + 3, "alpha", f"{abs(3 - f) / 3:.2f}")
        s.sv(15 + f, "set", k + 3, "scale", f"{0.25 + f / 8:.2f}")
    s.sv(18, "remove", k)
    s.sv(20, "spawn", k, CUBE, 170, 64, 0)
    s.sv(24, "remove", k + 3)
    s.sv(26, "spawn", k + 4, TWOBOX, 190, 128, 0)
    s.sv(26, "set", k + 4, "part", 0, TWOBOX, 0)
    s.sv(26, "set", k + 4, "part", 1, BOX, 0)
    s.sv(30, "set", k + 4, "part", 2, CUBE, 0)
    s.sv(34, "set", k + 4, "part", 0, TWOBOX, 1)
    s.sv(38, "set", k + 4, "part", 1, BALL, 0)
    s.sv(40, "spawn", k + 5, BALL, 230, 128, 0)
    s.sv(40, "set", k + 5, "lighting", 0, 5)  # the stub game's verb: the indexes of the entity's directional lights
    s.sv(44, "set", k + 5, "lighting", 2)
    s.sv(48, "set", k + 5, "lighting")
    return s


@scene
def kpnp_player() -> Scene:
    """The player over KPNP: walks forward and to the side, jumps, crouches and stands, turns and looks with the keys.
    The client predicts each command and the server's snapshots confirm it: on a level floor the client's prediction
    misses nothing."""
    s = new_kpnp(kpnp_player, frames=400)
    s.cl(130, "set cl_showmiss 1")  # after the player is placed: a placement is not a miss
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 64, 128, 40)
    for frame, command in (
        (140, "+forward"), (170, "-forward"), (175, "+moveright"), (195, "+forward"), (215, "-moveright"),
        (225, "-forward"), (230, "+moveup"), (240, "-moveup"), (270, "+movedown"), (295, "-movedown"),
        (310, "+left"), (330, "-left"), (335, "+right"), (355, "-right"), (360, "+lookup"), (370, "-lookup"),
    ):  # fmt: skip
        s.cl(frame, command)
    s.never.append("prediction miss")
    return s


@scene
def kpnp_effects() -> Scene:
    """Effects over KPNP: sounds from an entity, from the player and at a position, with their channels, volumes and
    time offsets; a temporary entity; the muzzle flash of the player's weapons."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_effects)
    s.home_files["sound/gen/tick.wav"] = wav()
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    s.sv(ENTER, "sound", k, 0, "gen/tick.wav", 1, 1, 0)
    s.sv(ENTER + 2, "sound", 1, 1, "gen/tick.wav", 0.5, 0, 0)
    s.sv(ENTER + 4, "sound", k, 2, "gen/tick.wav", 1, 2, 0.1)
    s.sv(ENTER + 6, "psound", 120, 128, 40, 0, "gen/tick.wav", 1, 1)
    te(s, ENTER + 8, "ROCKET_EXPLOSION", 140, 128, 40)
    te(s, ENTER + 10, "GUNSHOT", 100, 90, 40, UP)
    for i, weapon in enumerate((MZ_MACHINEGUN, MZ_SHOTGUN, MZ_PISTOL, MZ_PISTOL | MZ_SILENCED)):
        mflash(s, ENTER + 12 + 2 * i, 1, 1, weapon)
    return s


@scene
def kpnp_hud() -> Scene:
    """What the server tells the player over KPNP: prints of each level, a print to the player, centre prints, the
    layout, the inventory, the stats, the status bar's program, a line the client says that comes back as chat, and
    configuration strings set in the middle of the level."""
    s = new_kpnp(kpnp_hud)
    s.sv(ENTER, "print", PRINT_LOW, "a low print")
    s.sv(ENTER + 1, "print", PRINT_MEDIUM, "a medium print")
    s.sv(ENTER + 2, "print", PRINT_HIGH, "a high print")
    s.sv(ENTER + 3, "print", PRINT_CHAT, "someone: a chat line")
    s.sv(ENTER + 4, "cprint", "a print to the player alone")
    s.sv(ENTER + 5, "center", "one line in the centre")
    s.sv(ENTER + 9, "center", "three lines\nin the centre\nof the screen")
    s.sv(ENTER + 12, "image", "/pics/gen_icon.tga")
    s.sv(ENTER + 13, "ps", "stat", STAT_LAYOUTS, 1)
    s.sv(ENTER + 13, "layout", "xv 32 yv 16 string scene xv 32 yv 32 picn /pics/gen_icon.tga")
    s.sv(ENTER + 15, "inventory", 1, 5, 7, 1, 40, 250)
    for i in range(6):
        s.sv(ENTER + 16 + i, "ps", "stat", STAT_HEALTH, 100 - 15 * i)
        s.sv(ENTER + 16 + i, "ps", "stat", STAT_AMMO, 50 - 3 * i)
    s.sv(ENTER + 16, "ps", "stat", STAT_AMMO_ICON, 1)
    s.sv(ENTER + 18, "ps", "stat", STAT_FRAGS, 3)
    s.sv(ENTER + 23, "cs", "statusbar", 0, "xv 0 yb -24 string scene xl 8 yt 40 num 3 1")
    s.sv(ENTER + 25, "layout", "xv 64 yv 48 string changed")
    s.sv(ENTER + 27, "inventory", 1, 4, 40, 249, 41, 3)
    s.sv(ENTER + 30, "cs", "general", 0, "set in the middle of the level")
    s.sv(ENTER + 31, "cs", "light", 1, "az")
    s.sv(ENTER + 32, "cs", "name", 0, "renamed")
    s.sv(ENTER + 33, "model", ANIM)
    s.sv(ENTER + 34, "spawn", KPNP_FIRST, ANIM, 180, 128, 0)
    s.sv(ENTER + 36, "ps", "stat", STAT_LAYOUTS, 0)
    s.cl(120, "say first line of the scene")
    s.prints += [
        "unnamed: first line of the scene",
        "a low print",
        "a medium print",
        "a high print",
        "someone: a chat line",
        "a print to the player alone",
    ]
    return s


@scene
def kpnp_stuff() -> Scene:
    """One stuffed message over KPNP holds a say (the client sends it back with cmd), a bind, a sound to play and an
    exec, and the client runs it as it runs it over protocol 32: the say reaches the server and comes back as a chat
    print, the bind is in the list of binds as the server's, the exec's file runs and the sound is registered. The
    client-state log is the protocol 32 twin's."""
    s = new_kpnp(kpnp_stuff)
    s.home_files["kpnp_stuffed.cfg"] = "set kpnp_ran 1\n"
    s.cl(5, "set kpnp_ran 0")
    s.sv(ENTER, "stuff", "cmd say stuffed say\nbind j +moveup\nplay gen/stuffed.wav\nexec kpnp_stuffed.cfg\n")
    s.cl(150, "kpnp_ran")
    s.cl(160, "bindlist")
    s.cl(170, "soundlist")
    s.prints += [
        "unnamed: stuffed say",
        '"kpnp_ran" is "1"',
        'j "+moveup" (server)',
        "  not loaded  : gen/stuffed.wav",
    ]
    s.never += ["is not run", '"kpnp_ran" is "0"']
    return s


# ---- a game's console text over KPNP: the words kpnp_game_text and host.game_words (gamewords.py) send ----
# The stub game stuffs what a game's code stuffs to its clients, and answers a word the client does not know (a check
# word: a first word that starts with kpcheck or with byte 127) with the name and the arguments it got, so that the
# expanded values show. A scene's word cannot hold a double quote, so a cvar set to a quoted value is in kpgame.cfg,
# which the stuffed text execs.

DEL = chr(127)  # the first byte of a game's check word, and of kpded2's patch words
GAME_PRESETS = (  # the player's settings before the game's text: each is changed by it, or shown by a check word
    "set kpver 1.22",
    "set m_pitch 0.011",
    "set m_yaw 0.011",
    "set gl_clear 0",
    "set gl_polyblend 1",
    "set fov 90",
    "set sensitivity 3",
    "set cl_nodelta 1",
    "set kpran 0",
    "set kpcv x",
    "set antilag 0",
)
GAME_CFG = 'set kpran 1\nset kpcv ""\nset antilag "1"\n'
GAME_BEGIN = "kpcheckb $kpver\n"  # stuffed from ClientBegin: before the client's first snapshot, on KPNP
# the messages of one pass, in order; seven are forwarded, the most protocol 32's server runs from one packet
GAME_WORDS = (
    "kpcheckv $kpver\n",
    f"{DEL}kpchk $m_pitch $gl_clear $gl_polyblend\n",
    f"{DEL}p nosuchword\n",  # kpded2's patch word: never acted on, never forwarded
    "exec kpgame.cfg\n",
    "fov 75\n",
    "sensitivity 4.5\n",
    "m_pitch 0.022\n",
    "m_yaw 0.022\n",
    "gl_polyblend 2\n",
    "cl_nodelta 0\n",
    "cmd kpcheckc $fov\n",
    "bind j +moveup\n",
    "bindlist\n",
    "play gen/stuffed.wav\n",
    "unbind j\n",
    "set kpsplit ",  # the first half of a command; the next word is the second half (GAME_SPLIT)
    "joined\n",
    "kpchecks $kpsplit\n",
    "kpcheckx $fov $sensitivity $m_pitch $m_yaw $gl_polyblend $cl_nodelta\n",
    "kpcheckg $kpran x$kpcv $antilag\n",
)
GAME_ANSWERS = (  # what the first pass makes the client print, with the answers of the stub game
    "check name=[kpcheckb] args=[1.22]",
    "check name=[kpcheckv] args=[1.22]",
    "check name=[?kpchk] args=[0.011 0 1]",
    "check name=[kpcheckx] args=[75 4.5 0.022 0.022 2 0]",
    "check name=[kpcheckc] args=[75]",
    "check name=[kpcheckg] args=[1 x 1]",
    'Server bound j to "+moveup"',
    'j "+moveup" (server)',
    "unbind can only be used locally: unbind j",
)
GAME_LATER = (  # the second pass, after the player set kpver again and the first pass changed the other settings
    "check name=[kpcheckv] args=[1.23]",
    "check name=[?kpchk] args=[0.022 0 2]",
)
GAME_NEVER = ("is not run", "check name=[?p]", 'Unknown command "kpcheck', f'Unknown command "{DEL}')
GAME_CVARS = (  # a cvar and its value after the first pass: the client prints it when asked
    ("fov", "75"),
    ("sensitivity", "4.5"),
    ("m_pitch", "0.022"),
    ("m_yaw", "0.022"),
    ("gl_polyblend", "2"),
    ("cl_nodelta", "0"),
    ("antilag", "1"),
    ("kpran", "1"),
    ("kpcv", ""),
)
# the split command's check word: the client's command buffer ends a line at the end of each message of server text,
# on both protocols, so the two halves join only when they are in one message
GAME_SPLIT = ("check name=[kpchecks] args=[]", "check name=[kpchecks] args=[joined]")
GAME_TEXT_MAX = 1023  # what beginstuff holds


def game_text_words(s: Scene, tail: str | None = None) -> None:
    """a game's text for the scene s: the player's settings (cl lines of frame 1), kpgame.cfg, the word stuffed from
    ClientBegin, and (tail None, a host scene) the pass of words at ENTER and again at ENTER + 6, after the player sets
    kpver again at host frame 130, with the answers each must print. With a tail (host.game_words: a real client, for
    which no frame says when it is in the game) one message from ClientBegin holds the word, the pass and the tail, and
    only the first pass's answers are expected."""
    for preset in GAME_PRESETS:
        s.cl(1, preset)
    s.home_files["kpgame.cfg"] = GAME_CFG
    s.prints += GAME_ANSWERS
    s.never += GAME_NEVER
    if tail is not None:
        words = list(GAME_WORDS)  # a client without sound forwards play too: the rest waits a frame
        words.insert(words.index("cmd kpcheckc $fov\n") + 1, "wait\n")
        text = GAME_BEGIN + "".join(words) + tail
        if len(text) > GAME_TEXT_MAX:
            msg = f"a game's text of {len(text)} bytes is more than beginstuff holds"
            raise ValueError(msg)
        s.sv(0, "beginstuff", text)
        s.prints.append(GAME_SPLIT[1])
        return
    s.sv(0, "beginstuff", GAME_BEGIN)
    s.cl(130, "set kpver 1.23")
    for frame in (ENTER, ENTER + 6):
        for word in GAME_WORDS:
            s.sv(frame, "stuff", word)
    s.prints += [GAME_SPLIT[0], *GAME_LATER]


@scene
def kpnp_game_text() -> Scene:
    """What a game stuffs to a client runs over KPNP as over protocol 32, against the protocol 32 twin: a check word
    from ClientBegin, before the client's first snapshot (it is forwarded to the game, which answers with what it
    got), then at ENTER and again later in the level a check word with cvars expanded, kpded2's patch word (never acted
    on, never forwarded), an exec of a file that sets cvars (one to an empty value, one in quotes), settings (fov,
    sensitivity, m_pitch, m_yaw, gl_polyblend, cl_nodelta), a cmd with a cvar to expand, a bind shown as the server's
    by bindlist, a sound to play, an unbind (refused by name), and a command split over two messages of one server
    frame, which does not join (each message ends a line, on both protocols: kpchecks shows the cvar empty). The
    answers show the values the words set, and the cl lines print the cvars. Never a line that says the text is not
    run, an unknown check word, or the answer to the patch word. The twin's client-state log holds the same prints."""
    s = new_kpnp(kpnp_game_text)
    game_text_words(s)
    for k, (cvar, value) in enumerate(GAME_CVARS):
        s.cl(200 + k, cvar)
        s.prints.append(f'"{cvar}" is "{value}"')
    s.cl(210, "soundlist")
    s.prints.append("  not loaded  : gen/stuffed.wav")
    return s


@scene
def kpnp_stuff_signon() -> Scene:
    """A game stuffs protocol 32's sign-on words in the middle of the level to a KPNP client: changing, precache,
    precache 1 and `cmd new`. The client stays in the game: it prints no change of map and goes to no loading plaque
    (a debug line says they are protocol 32's sign-on and not run), and the server counts the `new` the client
    forwards as one sign-on command ignored; the player's ClientBegin runs once. No twin: protocol 32 changes level on
    these words."""
    s = new_kpnp(kpnp_stuff_signon, twin=False)
    for k, text in enumerate(("changing", "precache", "precache 1", "cmd new")):
        s.sv(ENTER + 5 + k, "stuff", text + "\n")
    s.once.append(ENTERED)
    s.never += ["Changing map..."]
    s.log_count[CLIENT_CLOSED] = 1
    s.log_count[r"ev=kpnp\.closed conn=\S+ client=.* signon_ignored=1( |$)"] = 1  # the `new`, once
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_stuff_reconnect() -> Scene:
    """A game stuffs reconnect to a KPNP client in the middle of the level: the client closes its connection with the
    reason finished, connects again over KPNP and is in the game at the end. No twin: protocol 32's client reconnects
    through the netchan."""
    s = new_kpnp(kpnp_stuff_reconnect, frames=550, twin=False)
    s.sv(ENTER + 5, "stuff", "reconnect\n")
    s.prints.append(ENTERED)
    s.log += [r"ev=kpnp\.closed server=.* reason=finished"]
    s.log_count[CLIENT_CLOSED] = 2  # the first connection's, at the reconnect, and the second's, at the end
    s.log_count[r"ev=kpnp\.level conn=\S+ server="] = 2  # a level on each connection
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_game_sound() -> Scene:
    """A game that writes a sound message itself (message 11: the flags, the sound, the entity and channel, here with
    the volume and the attenuation in the last) over KPNP: three messages to the player alone, the first and the
    last reliable and the second not, each of a sound the game's sound table names. The client plays them as the
    protocol 32 twin does: the two client-state logs must be the same. kpnp_game_units checks each sound event's
    values."""
    s = new_kpnp(kpnp_game_sound)
    s.home_files["sound/gen/hand.wav"] = wav(300)
    s.sv(0, "cs", "sound", 1, "gen/hand.wav")
    channel = 1 * 8 + 2  # the player's entity, channel 2
    s.sv(ENTER, "msg", "unicast_r", "bbbs", 11, 8, 1, channel)
    s.sv(ENTER + 5, "msg", "unicast", "bbbs", 11, 8, 1, channel)
    s.sv(ENTER + 10, "msg", "unicast_r", "bbbbbs", 11, 11, 1, 128, 64, channel)
    return s


@scene
def kpnp_game_tail() -> Scene:
    """A game whose status bar runs past its configuration string's slot, over KPNP, against the protocol 32 twin: the
    bar is set padded with spaces to 128 bytes, which fill slots 7 and 8, so that its ending zero is the first byte of
    slot 9; then the game's own write of slot 9 adds the tail. The client's status bar string is the bar and the tail
    together, as in the twin's log (the cs lines of slots 7 and 9)."""
    s = new_kpnp(kpnp_game_tail)
    s.sv(ENTER, "cs", "statusbar", 0, "xv 0 yb -24 string head".ljust(128))
    s.sv(ENTER + 5, "cs", "statusbar", 2, "xv 0 yb -48 string tail")
    return s


@scene
def kpnp_kingpin() -> Scene:
    """Kingpin's own state over KPNP, against the protocol 32 twin: the level's two fogs (density and colour), a light
    flare and two junior lights, set before the client loads the level, an entity lit by the junior lights, one with
    second render flags (renderfx2) and a light flare set in the middle of the level."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_kingpin)
    s.sv(0, "cs", "density", 0, "0.0025")
    s.sv(0, "cs", "fogval", 0, "0.5 0.4 0.3")
    s.sv(0, "cs", "density2", 0, "0.001")
    s.sv(0, "cs", "fogval2", 0, "0.2 0.2 0.6")
    s.sv(0, "cs", "lightflare", 0, "1 2 160 96 64 24")
    s.sv(0, "cs", "junior", 0, "160 96 48 1 0.5 0.25 200 0")
    s.sv(0, "cs", "junior", 1, "220 128 48 0.25 0.5 1 150 0")
    s.sv(0, "spawn", k, BALL, 180, 112, 0)
    s.sv(0, "set", k, "lighting", 0, 1)
    s.sv(0, "spawn", k + 1, BOX, 200, 64, 0)
    s.sv(ENTER, "set", k + 1, "renderfx2", RF2_PASSLIGHT)
    s.sv(ENTER + 4, "cs", "lightflare", 1, "1 1 200 64 72 16")
    return s


@scene
def kpnp_junior_unset() -> Scene:
    """An entity lit by two junior lights over KPNP, against the protocol 32 twin: the first it names (entry 1) is
    never set, the second (entry 0) is. The KPNP client's list ends only past the entries the level declared for
    kp.juniors, so the entity takes entry 0's light after the empty one, as the protocol 32 client does."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_junior_unset)
    s.sv(0, "cs", "junior", 0, "160 96 48 1 0.5 0.25 200 0")
    s.sv(0, "spawn", k, BALL, 180, 112, 0)
    s.sv(0, "set", k, "lighting", 1, 0)
    return s


@scene
def kpnp_flare_again() -> Scene:
    """Light flares over KPNP: flares 0 and 1 are set before the client loads the level, and flare 0 is set again in
    the middle of it. Both flares stay: KPNP can set an entry again, and the list does not end there. No twin: protocol
    32 sends the flares in order, and its list ends at the flare set last."""
    s = new_kpnp(kpnp_flare_again, twin=False)
    s.sv(0, "cs", "lightflare", 0, "1 2 160 96 64 24")
    s.sv(0, "cs", "lightflare", 1, "1 1 200 64 72 16")
    s.sv(ENTER + 4, "cs", "lightflare", 0, "1 2 160 96 80 24")
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_old_origin() -> Scene:
    """An entity's old origin over KPNP, against the protocol 32 twin: a beam, whose old origin is its other end, moved
    each frame; an entity that teleports with its event, one moved more than 512 units without one, and one spawned
    during the level where it stays; the player teleports. A KPNP record carries an entity's old origin, a fresh field,
    only when it starts afresh, such as for an entity new to the client and for a beam whose far end moved, whose row
    the server marks; the client takes the others from the origins, as protocol 32's client does for an entity it shows
    already."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_old_origin)
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    s.sv(0, "spawn", k + 1, CUBE, 200, 160, 0)
    s.sv(0, "set", k + 1, "renderfx", RF_BEAM)
    s.sv(0, "set", k + 1, "frame", 4)  # a beam's width
    for f in range(ENTER, ENTER + 12):
        s.sv(f, "set", k + 1, "origin", 200 + 2 * (f - ENTER), 160, 0)
        s.sv(f, "set", k + 1, "old_origin", 120, 96 + 4 * (f - ENTER), 16)
    s.sv(ENTER + 2, "set", k, "origin", 176, 96, 0)
    s.sv(ENTER + 4, "set", k, "origin", 120, 200, 0)
    s.sv(ENTER + 4, "event", k, EV_OTHER_TELEPORT)
    s.sv(ENTER + 6, "set", k, "origin", 760, 200, 0)
    s.sv(ENTER + 8, "spawn", k + 2, BALL, 180, 128, 0)
    s.sv(ENTER + 10, "teleport", 128, 128, 24)
    return s


def beam_far_end(s: Scene, number: int, frames: range, far: Callable[[int], tuple[int, int, int]]) -> None:
    """entity number's far end (its old origin) set to far(frame) in each of frames: the stub game gives every entity
    its origin as its old origin at the start of each frame, so a beam's is set again in each"""
    for f in frames:
        s.sv(f, "set", number, "old_origin", *far(f))


@scene
def kpnp_beam() -> Scene:
    """Beams over KPNP, against the protocol 32 twin: a beam whose far end (its old origin, a fresh field) moves each
    frame while it stays; an entity that becomes a beam while it stays, whose far end then moves; and a beam spawned
    during the level, whose far end moves after it appears. The server marks each such row afresh, so its far end
    reaches the client in each frame, as protocol 32's, which sends a beam's old origin in every frame."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_beam, frames=300)
    s.sv(0, "spawn", k, CUBE, 200, 160, 0)
    s.sv(0, "set", k, "renderfx", RF_BEAM)
    s.sv(0, "set", k, "frame", 4)  # a beam's width
    beam_far_end(s, k, range(1, 29), lambda f: (120, 96 + 4 * min(max(f - ENTER, 0), 12), 16))
    s.sv(0, "spawn", k + 1, BOX, 160, 200, 0)
    s.sv(ENTER + 4, "set", k + 1, "renderfx", RF_BEAM)
    s.sv(ENTER + 4, "set", k + 1, "frame", 2)
    beam_far_end(s, k + 1, range(ENTER + 4, 29), lambda f: (80 + 6 * min(f - ENTER - 4, 8), 220, 8))
    s.sv(ENTER + 8, "spawn", k + 2, CUBE, 240, 96, 0)
    s.sv(ENTER + 8, "set", k + 2, "renderfx", RF_BEAM)
    s.sv(ENTER + 8, "set", k + 2, "frame", 4)
    beam_far_end(s, k + 2, range(ENTER + 8, 29), lambda f: (180, 40 + 5 * min(f - ENTER - 8, 8), 24))
    return s


RETAKE_EVERY = 4  # host_kpnp_every in the retaken scenes: the client's snapshot is made in one server frame of four
RETAKE_FRAMES = 1100  # host frames: 110 server frames, so that a recording holds MIN_FRAMES (kpnpdemo.py) snapshots
# the retaken scenes' beams under one number, each the frame it is spawned in, the frame it is removed in (0: it stays)
# and its far end. Scene frame f runs in server frame f - 1, and the client's snapshots are made in server frames that
# four divides. Beams two to five are spawned one scene frame after a removal, so the number is empty for one server
# frame with no snapshot. The sixth is spawned six frames after, so a snapshot falls in its absence
RETAKES = (
    (0, 20, (40, 220, 16)),
    (21, 32, (70, 220, 16)),
    (33, 44, (100, 220, 16)),
    (45, 56, (130, 220, 16)),
    (57, 68, (160, 220, 16)),
    (74, 0, (190, 220, 16)),
)


def stays_at(point: tuple[int, int, int]) -> Callable[[int], tuple[int, int, int]]:
    """a far end at point in every frame"""
    return lambda _: point


def beam_retaken(f: Callable[[], Scene], *, marks: bool) -> Scene:
    """a beam whose number is freed and taken by a new beam, with another far end, five times (RETAKES), while the
    client is sent a snapshot in one server frame of four (host_kpnp_every); without marks, the server gives the
    library no row marked afresh (host_kpnp_nomarks)"""
    k = KPNP_FIRST
    s = new_kpnp(f, frames=RETAKE_FRAMES, twin=False)
    s.cl(5, f"set host_kpnp_every {RETAKE_EVERY}")
    if not marks:
        s.cl(5, "set host_kpnp_nomarks 1")
    for spawn, removed, far in RETAKES:
        s.sv(spawn, "spawn", k, CUBE, 180 + spawn // 2, 160, 0)  # within the room
        s.sv(spawn, "set", k, "renderfx", RF_BEAM)
        s.sv(spawn, "set", k, "frame", 4)
        beam_far_end(s, k, range(max(spawn, 1), removed or RETAKE_FRAMES // 10 - 2), stays_at(far))
        if removed:
            s.sv(removed, "remove", k)
    return s


@scene
def kpnp_beam_retaken() -> Scene:
    """A beam's number freed and taken by a new beam with another far end, five times, while the client is sent a
    snapshot in one server frame of four (host_kpnp_every 4), as a client whose interval or rate leaves frames without
    one: four of the beams are away for one server frame, in which no snapshot is made for the client, so the client
    sees the beam stay and protocol 32's would draw the new far end (it sends a beam's old origin in every frame); the
    fifth is away over a snapshot. The server marks a beam's row afresh when it had no row at the tick before, so the
    client draws each new far end."""
    s = beam_retaken(kpnp_beam_retaken, marks=True)
    s.state += [f" old_origin={x},{y},{z}" for _, _, (x, y, z) in RETAKES]
    return s


@scene
def kpnp_beam_retaken_nomarks() -> Scene:
    """kpnp_beam_retaken with the server's marks left out (host_kpnp_nomarks 1), the break its marks prevent: the four
    beams that are away for one server frame, between two snapshots, keep the far end the client held, and never show
    their own; the fifth, away over a snapshot, shows its own, sent whole by libkpnp's rule for an entity that a
    snapshot made after the client's base did not hold."""
    s = beam_retaken(kpnp_beam_retaken_nomarks, marks=False)
    s.state += [f" old_origin={x},{y},{z}" for x, y, z in (RETAKES[0][2], RETAKES[-1][2])]
    s.state_never += [f" old_origin={x},{y},{z}" for _, _, (x, y, z) in RETAKES[1:-1]]
    return s


@scene
def kpnp_stuff_macro() -> Scene:
    """A stuffed command for the server holds cvar macros: the client fills them in before it sends the command, as
    the protocol 32 client does (the server's say shows the player's value), and refuses the player's private cvar, so
    the password is not sent. Both clients show the same lines (the twin of stuff_refused's last two commands)."""
    s = new_kpnp(kpnp_stuff_macro)
    s.cl(20, "set rcon_password kpsecret")
    s.cl(21, "set kpshared visible")
    s.sv(ENTER, "stuff", "cmd say $rcon_password\ncmd say shared $kpshared\n")
    s.prints += [
        "rcon_password can only be used locally: cmd say $rcon_password",
        "unnamed: shared visible",
    ]
    s.never += ["kpsecret", "$kpshared"]
    return s


@scene
def kpnp_print_spoof() -> Scene:
    """A refusal print arrives from an address other than the server's while the client is connecting (host_spoof, a
    command of the host that puts a connectionless datagram in the client's queue from the given address; the first
    log shows its print between the connect and the server's answer): the text is shown and the attempt goes on, so
    the client enters the game over KPNP. No twin: a print from another address in the frame the client enters comes
    before the server's "entered the game" over protocol 32 and after it over KPNP."""
    s = new_kpnp(kpnp_print_spoof, twin=False)
    for frame in range(1, 7):  # the attempt is open in frame 2; the others show the print does no harm before or after
        s.cl(frame, 'host_spoof 127.0.0.1:27999 print "Server is full"')
    s.prints.append("Server is full")
    s.never += ["The server refused the connection.", "The server's answer cannot be used with KPNP"]
    return s


@scene
def kpnp_table_bound() -> Scene:
    """The client's bound on a server's table: from the second level on the server declares kp.lightstyles, a table
    that cannot pass protocol 32's size, with more entries than the client holds (host_kpnp_widen, a setting of the
    host that widens one table the server declares). The client refuses that level with a line naming the table and
    leaves; the first level is played as usual. (The server runs in the client's process, and a client with no
    connection joins its own server again, so it is refused again each time.)"""
    s = new(kpnp_table_bound)
    s.kpnp, s.twin = True, False
    s.cl(5, 'set host_kpnp_widen "kp.lightstyles 1024"')
    s.sv(ENTER + 10, "changemap", MAP)
    s.prints.append("kp.lightstyles has 1024 entries, the most held is 256")
    return s


@scene
def kpnp_sound_pitch() -> Scene:
    """The client's bound on a sound's pitch: a sound of a few samples on the voice channel with the time offset
    -0.00001 (voice_test 0.00001 has the server give every voice sound that pitch), closer to 0 than protocol 32's
    smallest step. The client plays it without a pitch change, as protocol 32's byte gives, and stays in the game."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_sound_pitch)
    s.home_files["sound/gen/short.wav"] = wav(ms=2)
    s.cl(5, "set voice_test 0.00001")
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    s.sv(ENTER, "sound", k, 2, "gen/short.wav", 1, 1, 0)
    return s


# the client's console line, once a level, for a server's KP_sound values it left out (client/cl_kpnpstate.c)
SOUND_DROPPED = "kp.sound: KP_sound values out of range are left out of this level's sounds"


@scene
def kpnp_sound_bounds() -> Scene:
    """A server that sends kp.sound's KP_sound fields out of the range KP_DRAFT_SOUND_1 allows (host_kpnp_sound: a
    start of 4,000,000,000 ms, a low-pass of 20,001 Hz, a dry share of 300, and flags with every bit the header does
    not define, which a receiver ignores) on three sounds: the client plays each without those values, prints one
    console line for the level, keeps the connection and plays on. The stub game looks the extension up on the first
    level (soundext), after that level's classes are declared, so the second level is the one that declares the
    fields, and the sounds are sent there."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_sound_bounds, frames=500, twin=False)
    s.home_files["sound/gen/short.wav"] = wav(ms=200)
    s.cl(5, 'set host_kpnp_sound "4000000000 20001 300 4294967288"')
    s.sv(ENTER, "soundext")
    s.sv(ENTER + 2, "changemap", MAP)
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    for i in range(3):
        s.sv(ENTER + 2 * i, "sound", k, 3 + i, "gen/short.wav", 1, 1, 0)
    s.once.append(SOUND_DROPPED)
    s.log_count[CLIENT_CLOSED] = 1  # the connection is closed once, at the end
    s.log += [CLIENT_CLOSED + r".* reason=finished "]
    return s


@scene
def kpnp_rcon() -> Scene:
    """An rcon command on a KPNP connection reaches this server (its password goes to the address of the server the
    client is connected to): the server runs echo and the output comes back as a print."""
    s = new_kpnp(kpnp_rcon)
    s.cl(5, "set rcon_password kpsecret")
    s.cl(130, "rcon echo the rcon command reached the server")
    s.prints.append("the rcon command reached the server ")  # echo ends each word with a space
    s.never.append("Bad rcon_password")  # (the server's own "Rcon from" line holds the password: one process)
    return s


# ---- the client over KPNP: maps protocol 32 cannot play, a level change, a starved link, a crowd ----


# the close lines of a normal run: no fault, no failure to hold a snapshot, no protocol error, no snapshot dropped
CLOSED_NORMAL = [
    r"ev=kpnp\.closed .*cause=(fault|cannot_hold)",
    r"ev=kpnp\.closed .*reason=(cannot_hold|protocol)",
    r"ev=kpnp\.closed conn=\S+ client=.* snaps_dropped=[1-9]",
]
CLIENT_CLOSED = r"ev=kpnp\.closed server="
CLIENT_RESTARTED = CLIENT_CLOSED + r".* reason=restart "  # the client's close line of a connection the server restarted
# the server's close line of a connection it restarted; the local client's own says so only when it reads the server's
# close, not at a load or a map, which drop it in the same frame
SERVER_RESTARTED = r"ev=kpnp\.closed conn=\S+ client=.* reason=restart "
# the server's open line of a KPNP connection: one for each ClientConnect the game heard of a KPNP client
SERVER_OPENED = r"ev=kpnp\.open conn=\S+ slot="
ENTERED = "unnamed entered the game"  # the stub game's print when the player's ClientBegin runs
# what a local protocol 32 player is sent at a change to a level beyond protocol 32 (server/sv_main.c SV_ReconnectLocal)
RECONNECTED = "connecting again over KPNP"


def in_the_rooms(s: Scene, k: int) -> None:
    """the area portal of gen_areas between rooms 0 and 1 opens and closes with a box in room 1 and one in room 0, and
    the player stands in room 1 (as qbsp_areas_walk does), from server frame ENTER on"""
    s.sv(0, "spawn", k, BOX, room_x(1), 128, 0)
    s.sv(0, "spawn", k + 1, TWOBOX, room_x(0), 128, 0)
    s.sv(0, "portal", 1, "open")
    s.sv(ENTER + 2, "portal", 1, "closed")
    s.sv(ENTER + 6, "portal", 1, "open")


@scene
def kpnp_qbsp_areas() -> Scene:
    """A QBSP map with 3,001 areas over KPNP: the player starts in room 1 of gen_areas and walks through the rooms while
    the area portal between rooms 0 and 1 opens and closes. A snapshot carries the whole run of area bits, 376 bytes,
    where protocol 32 holds 255: every frame line of the client shows the length, the renderer is given the same
    length, and the client is not dropped. No twin: protocol 32 carries 255 of the 376 bytes."""
    s = new_kpnp(kpnp_qbsp_areas, twin=False)
    s.map = MAP_AREAS
    in_the_rooms(s, KPNP_FIRST)
    along_the_map(s, (room_x(1), 128, 40))
    s.frame_text = " areabytes=376"
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_qbsp_rooms() -> Scene:
    """A QBSP map that protocol 32 clients cannot play, gen_rooms_q (gen_rooms in the QBSP layout), over KPNP, the
    player walking and an area portal opening and closing between the rooms; both protocols carry the map's one byte of
    area bits. The twin is the protocol 32 client of the same process, which the server admits on a map that is not
    open to protocol 32 clients: the two logs differ only as kpnp.rules allows."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_qbsp_rooms)
    s.map = MAP_QBSP
    s.sv(0, "spawn", k, BOX, 384, 128, 0)
    s.sv(0, "spawn", k + 1, TWOBOX, 160, 128, 0)
    s.sv(0, "portal", 1, "open")
    s.sv(ENTER + 2, "portal", 1, "closed")
    s.sv(ENTER + 6, "set", k, "frame", 2)
    s.sv(ENTER + 8, "portal", 1, "open")
    s.cl(130, "set cl_showmiss 1")  # after the player is placed: a placement is not a miss
    along_the_map(s, (64, 128, 40))
    s.never.append("prediction miss")
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_level_change() -> Scene:
    """Level changes in the middle of a KPNP connection (gamemap), from gen_rooms, with a few areas and one byte of area
    bits, to gen_areas, with 3,001 areas and 376, twice, the second three server frames after the first while nothing
    the server sends reaches the client (host_netdrop): the client reads the third level's LEVEL with the second's,
    before it can enter the second, and its entry of the second is refused as replaced, which is no error. The
    connection stays (the client's kpnp.level events have the serials 2 and 3, and it has one kpnp.closed event, at the
    end), the client loads the new map, its frames carry the 376 bytes of area bits and its prediction misses nothing
    on the floor. The shorter run of the first level must not be read as the new one's. No twin: protocol 32 carries
    255 of the 376 bytes."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_level_change, frames=550, twin=False)
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    s.sv(5, "glide", k, 0, 8, 0, 0, 0, 0, 18)
    s.sv(ENTER + 10, "changemap", MAP_AREAS)
    # the second level's only line, after its spawn (a line run as a level spawns waits for a client's begin): the
    # client hears nothing of it meanwhile, so it reads the third's LEVEL with the second's
    s.sv(3, "changemap", MAP_AREAS)
    s.cl(160, "host_netdrop 600")
    in_the_rooms(s, k)  # (the third level's lines)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", room_x(1), 128, 40)
    s.cl(350, "set cl_showmiss 1")  # after the player is placed on the new map: a placement is not a miss
    for frame, command in ((360, "+forward"), (400, "-forward"), (405, "+moveright"), (450, "-moveright")):
        s.cl(frame, command)
    s.last_frame_text = " areabytes=376"
    s.never.append("prediction miss")
    s.prints += [ENTERED, "host_netdrop 600"]
    s.log += [
        r"ev=kpnp\.level conn=\S+ server=\S+ serial=2 map=\S*gen_areas",
        r"ev=kpnp\.level conn=\S+ server=\S+ serial=3 map=\S*gen_areas",
    ]
    s.log_count[r"ev=kpnp\.level conn=\S+ server="] = 3  # the three levels, on one connection
    s.log_count[CLIENT_CLOSED] = 1  # the connection is closed once, at the end
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_starved() -> Scene:
    """A starved link: for four seconds, longer than the library's 32 snapshots at ten a second, nothing the server
    sends reaches the client (host_netdrop; what the client sends does). The client takes in no new frame, still draws
    the last one's entities each frame, and stays in the game and connected (the library gives a connection up after
    thirty seconds of silence at least); frames resume after, and the client's close line counts the snapshots it
    missed. No twin: protocol 32 loses what arrives over the same four seconds differently."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_starved, frames=800, twin=False)
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    s.sv(5, "glide", k, 0, 8, 0, 0, 0, 0, 18)
    s.sv(0, "spawn", k + 1, TWOBOX, 200, 160, 0)
    s.sv(65, "glide", k, 0, -4, 0, 0, 0, 0, 40)  # after the link is up again
    s.cl(200, "host_netdrop 4000")
    s.prints.append("host_netdrop 4000")
    s.gap_ticks = 350  # (the host's frames are 10 ms)
    s.log += [CLIENT_CLOSED + r".* snaps_missed=[1-9]"]
    s.log_count[CLIENT_CLOSED] = 1
    s.log_never += [r"ev=kpnp\.closed .*cause=(timeout|fault|cannot_hold)", r"ev=kpnp\.closed .*reason=protocol"]
    return s


@scene
def kpnp_stuff_begin() -> Scene:
    """A game stuffs "cmd begin" to a KPNP client, as a mod's code written for protocol 32 may: the client forwards it
    to the server (it is a command of the console), and the server ignores it: the player's ClientBegin runs once, and
    the server's close line counts one sign-on command ignored. No twin: over protocol 32 the command begins the
    game again."""
    s = new_kpnp(kpnp_stuff_begin, twin=False)
    s.sv(ENTER, "stuff", "cmd begin\n")
    s.once.append(ENTERED)
    s.log += [r"ev=kpnp\.closed conn=\S+ client=.* signon_ignored=1( |$)"]
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_crowd() -> Scene:
    """A crowd over KPNP: 150 entities glide in one room from the client's entry to the end of the scene, every one
    changing in every snapshot. The client's frames follow what arrives. The scene has its own hash; the numbers of its
    protocol 32 twin are reported (twinstats.py) and its log's differences from the twin's are shown, not failed on.
    The client is the server's local one, whose rate the library does not apply (KP-RFC 0003 4.8), so nothing is held
    back here: the held-back snapshots of a crowd are the twin runs' and the play-test's to show."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_crowd)
    s.report_twin = True
    for i in range(150):
        column, row = i % 10, i // 10
        x, y = 90 + 12 * column, 50 + 10 * row
        s.sv(0, "spawn", k + i, BOX, x, y, 0)
        sign = 1 if i % 2 else -1
        s.sv(ENTER, "glide", k + i, 0.2 * sign, 0.1 * -sign, 0.05 * sign, 0, 4 * sign, 0, 100)
    s.log_never += [r"ev=kpnp\.closed .*cause=(fault|cannot_hold)", r"ev=kpnp\.closed .*reason=(cannot_hold|protocol)"]
    return s


@scene
def kpnp_vis_long() -> Scene:
    """The client's bound on a snapshot's area bits: on gen_areas (3,001 areas, 376 bytes of area bits) the client is
    made to count 8 areas in its map from the start (host_areas, a setting of the host that the map's area count reads,
    set after the server has sized its frames for the map), as a client whose map has fewer areas than the server's
    would. The client closes the connection at its first snapshot with a line naming the length and the areas, and
    reads nothing of the run. The setting is then taken back, and the client, which joins its own server again, plays
    on a new connection (no twin)."""
    s = new_kpnp(kpnp_vis_long, twin=False)
    s.map = MAP_AREAS
    s.cl(5, "set host_areas 8")
    s.cl(60, "set host_areas 0")  # after the first close
    s.prints.append("the snapshot's area bits are 376 bytes, the map has 8 areas")
    s.log += [CLIENT_CLOSED + r".* reason=cannot_hold "]
    return s


# ---- the client over KPNP on a wide level (the extension KP_DRAFT_MOVE_WIDE_1): positions past 4,096 units ----

MAP_WIDE = "gen_wide"  # a corridor along x from -40,000 to 40,000, 256 wide and high (y and z 0 to 256)
WIDE = (-40000, 0, 0, 40000, 256, 256)  # the stub game's wide line: the level that spawns next is declared wide
SINGLE = ("deathmatch 0", "maxclients 1", "sv_kpnp 0")  # a single player game: the host's own player only


def new_wide(f: Callable[[], Scene], frames: int = FRAMES) -> Scene:
    """a KPNP scene on gen_wide, declared wide as it spawns, with no protocol 32 twin (a wide level refuses protocol 32
    clients); the connection ends normally"""
    s = new_kpnp(f, frames, twin=False)
    s.map = MAP_WIDE
    s.sv(0, "wide", *WIDE)
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_wide_walk() -> Scene:
    """The player walks along gen_wide's corridor from x = 3,950 past 4,096 units, where protocol 32's 16-bit position
    ends: the server moves it through the extension, the snapshots carry the position whole, and the client predicts
    each command with the wide move and misses no more than over kp.pmove (kpnp_player): nothing on a level floor. The
    last frame holds the position past 16 bits (pmw=)."""
    s = new_wide(kpnp_wide_walk, frames=400)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 3950, 128, 40)
    s.cl(130, "set cl_showmiss 1")  # after the player is placed: a placement is not a miss
    s.cl(140, "+forward")
    s.cl(300, "-forward")
    s.never.append("prediction miss")
    s.last_frame_text = " pmw="
    return s


@scene
def kpnp_wide_view() -> Scene:
    """The view at x = 30,000 of gen_wide, with a box in front of the player: the player's position in the frames
    (pmw=), the view's origin and the box are where the server put them, not cut to 16 bits."""
    s = new_wide(kpnp_wide_view)
    s.sv(0, "spawn", KPNP_FIRST, BOX, 30100, 128, 0)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 30000, 128, 40)
    s.last_frame_text = " pmw=240000,1024,"
    return s


@scene
def kpnp_wide_tent() -> Scene:
    """Two temporary entities near x = 20,000 of gen_wide, beside the player: the server sends the game's messages as
    GAMEDATA (the items of its write calls) and the client reads each position whole, where protocol 32's short would
    wrap. The connection stays open."""
    s = new_wide(kpnp_wide_tent)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 20000, 128, 40)
    te(s, ENTER + 4, "ROCKET_EXPLOSION", 20100, 128, 40)
    te(s, ENTER + 8, "ROCKET_EXPLOSION", 20060, 90, 40)
    s.last_frame_text = " pmw=160000,1024,"
    return s


@scene
def kpnp_wide_none() -> Scene:
    """A level whose movement the client does not know (host_kpnp_movement: the server names kp.pmove.test, with no
    identity): the client stays connected and does not predict; the player walks by the server's frames alone."""
    s = new_kpnp(kpnp_wide_none, twin=False)
    s.settings = ("host_kpnp_movement kp.pmove.test",)  # before the level starts
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 64, 128, 40)
    s.cl(140, "+forward")
    s.cl(190, "-forward")
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_wide_listen() -> Scene:
    """A listen server with sv_kpnp 0 (a deathmatch for two) starts a wide level: the server object serves the local
    client alone, the console says that the local client plays the level over KPNP and that only the host can
    join, and the host's player joins over KPNP through the in-memory loopback and is in the game at the end."""
    s = new_wide(kpnp_wide_listen)
    s.settings = ("sv_kpnp 0",)
    s.prints += [
        "The map gen_wide uses wide movement: the local client plays it over KPNP.",
        "This level uses wide movement: only the host can join (KPNP is off for other machines).",
        ENTERED,
    ]
    return s


@scene
def kpnp_wide_classic_range() -> Scene:
    """A classic level's player row with a position beyond 16 bits (host_kpnp_far: the server adds 300,000 eighths to
    the x it writes): the client cannot hold it on a level of kp.pmove, closes the connection with CANNOT_HOLD and a
    line naming the position, and takes nothing of the snapshot. The setting is then taken back, and the client, which
    joins its own server again, plays on a new connection."""
    s = new_kpnp(kpnp_wide_classic_range, twin=False)
    s.cl(5, "set host_kpnp_far 300000")
    s.cl(60, "set host_kpnp_far 0")  # after the first close
    s.prints.append(
        "the player: a position of 301024,1024,256 or a velocity of 0,0,0 eighths, beyond the classic move's 16 bits"
    )
    s.log += [CLIENT_CLOSED + r".* reason=cannot_hold "]
    return s


@scene
def kpnp_wide_single() -> Scene:
    """A single player game (maxclients 1, sv_kpnp 0) that goes from a classic level to a wide one on one KPNP
    connection: the host's player joins gen_rooms over KPNP through the in-memory loopback, a pause and its end, then
    gamemap to gen_wide, which is declared wide. The player is not reconnected there: the game hears neither
    ClientDisconnect nor a second ClientConnect (the server opens one connection), the client reads the wide level's
    LEVEL on the same connection (its kpnp.level event of serial 2) and nothing tells it to connect again. On the wide
    level a pause and its end, then a save and a load of it (the stub game asks for the level the load spawns to be
    declared wide again): the load closes the connection as a restart, and the client joins the loaded level on a new
    one (the server's second) and is in the game at the end."""
    s = new_kpnp(kpnp_wide_single, frames=1100, twin=False)
    s.settings = SINGLE
    s.cl(60, "pause")
    s.cl(80, "pause")
    s.sv(ENTER + 5, "changemap", MAP_WIDE)
    s.sv(0, "wide", *WIDE)
    s.sv(5, "wide", *WIDE)  # for the level the load spawns
    s.sv(30, "ps", "stat", 1, 100)  # STAT_HEALTH, once the player is in again: a player who is not dead can be saved
    s.cl(600, "pause")
    s.cl(630, "pause")
    s.cl(680, "save wide1")
    s.cl(760, "load wide1")
    s.prints += [ENTERED, "Saving game...", "Loading game..."]
    s.never.append(RECONNECTED)
    s.log += [r"ev=kpnp\.level conn=\S+ server=\S+ serial=2 map=\S*gen_wide", SERVER_RESTARTED]
    s.log_count[SERVER_OPENED] = 2  # the first level's connection, and the load's
    s.log_count[CLIENT_CLOSED] = 2  # at the load, and at the end
    s.log_never += CLOSED_NORMAL
    return s


# ---- the client over KPNP: wide resource tables (KP_DRAFT_TABLES_1), on gen_models300 ----
# gen_models300 has 300 brush models: the stub game declares its tables from the scene's `tables` line (frame 0 of the
# map it belongs to) and `register` names generated models, sounds and pictures, so that every table passes its classic
# size. The first model past the map's own is 303 (brush models + 3), so models/gen/many/c097.md2 is model 400 and
# c197.md2 model 500; the sounds start at 1, so gen/many/w449.wav is sound 450. The map's door is the first of the
# entities after the client slots, and a second brush entity (gen_brush, on *254) follows it.

MAP_MODELS300 = "gen_models300"
TABLES = (1000, 600, 400)  # the models, sounds and pictures a level with wide tables declares
MODEL_400, MODEL_500 = "models/gen/many/c097.md2", "models/gen/many/c197.md2"
SOUND_450 = "gen/many/w449.wav"
TABLES_FIRST = KPNP_FIRST + 1  # the first entity number past the door and the second brush entity (two client slots)


def tables_level(s: Scene, *, remote: bool = True) -> None:
    """the level the scene is on (the map index so far) declares wide tables as it spawns, and names 300 models, 500
    sounds and 300 pictures past their classic sizes (with the game's own icon first, the pictures take 2 to 301); the
    server's console says the level uses wide tables, and with remote (a server others may join) that only KPNP clients
    can (the game's own lines are developer prints, not in the scene's console)"""
    s.sv(0, "tables", *TABLES)
    s.sv(0, "register", "models", 300)
    s.sv(0, "register", "sounds", 500)
    s.sv(0, "register", "images", 300)
    tail = ", and only KPNP clients can join." if remote else "."
    s.prints.append(f"The map {MAP_MODELS300} uses wide tables: the local client plays it over KPNP{tail}")


def new_tables(f: Callable[[], Scene], frames: int = FRAMES) -> Scene:
    """a KPNP scene on gen_models300 with wide tables declared as it spawns, no protocol 32 twin (a level with wide
    tables refuses protocol 32 clients); the connection ends normally"""
    s = new_kpnp(f, frames, twin=False)
    s.map = MAP_MODELS300
    tables_level(s)
    s.log_never += CLOSED_NORMAL
    return s


def tables_entities(s: Scene, k: int) -> None:
    """what a level with wide tables shows: an entity whose model is 400, one whose part is model 500, a sound of index
    450, and an ammo icon of index 300 on the status bar"""
    s.sv(0, "spawn", k, MODEL_400, 160, 96, 0)
    s.sv(0, "spawn", k + 1, BOX, 220, 96, 0)
    s.sv(ENTER, "set", k + 1, "part", 0, MODEL_500, 0)
    s.sv(ENTER, "ps", "stat", STAT_AMMO_ICON, 300)
    s.sv(ENTER, "ps", "stat", STAT_AMMO, 12)
    s.sv(ENTER + 5, "sound", k, 2, SOUND_450, 1, 1, 0)


@scene
def kpnp_tables_level() -> Scene:
    """A level with wide tables over KPNP: gen_models300 declares 1,000 models, 600 sounds and 400 pictures, with 300
    brush models (the door is *300, a second brush entity is on *254). The client holds the tables at the level's
    sizes and sets their entries: the door and the second brush entity are drawn and solid as brush models (not as the
    player's model, which is index 255), an entity whose model is 400 and a part whose model is 500 are drawn, a sound
    of index 450 is played and an ammo icon of index 300 is on the status bar. A video restart (host_unprep) and a
    sound restart in the middle of the level register every table entry again."""
    s = new_tables(kpnp_tables_level, frames=400)
    tables_entities(s, TABLES_FIRST)
    s.cl(200, "host_unprep")
    s.cl(230, "snd_restart")
    s.sv(ENTER + 30, "sound", TABLES_FIRST, 2, SOUND_450, 1, 1, 0)  # after both restarts
    s.never += ["is not held", "past the level's tables"]
    return s


@scene
def kpnp_tables_demo() -> Scene:
    """A level with wide tables, to be recorded and played as a KPNP demo (host/kpnpdemo.py): the demo records the
    tables at their declared sizes, and its play allocates from them and shows what the live play showed, an entity
    of model 400, a part of model 500, a sound of index 450 and an ammo icon of index 300."""
    s = new_tables(kpnp_tables_demo, frames=300)
    tables_entities(s, TABLES_FIRST)
    return s


@scene
def kpnp_tables_single() -> Scene:
    """A single player game (maxclients 1, sv_kpnp 0) through classic, wide and classic levels to a wide one again on
    one KPNP connection: from gen_rooms to gen_models300 with wide tables, back to gen_rooms, and to gen_models300
    again, each level's LEVEL on the connection the first level opened (its kpnp.level events of serials 2 to 4): the
    player is not reconnected at a change to a level with wide tables, and the game hears neither ClientDisconnect nor a
    second ClientConnect there. A model registered in play on the last level is set after the level began (a table entry
    past the classic range, sent as TABLE_SET); then a save and a load give the level back with that entry: the load
    closes the connection as a restart and the client joins on a new one, and is in the game at the end. Every level
    starts from the classic table sizes."""
    s = new_kpnp(kpnp_tables_single, frames=1700, twin=False)
    s.settings = SINGLE
    s.sv(ENTER + 5, "changemap", MAP_MODELS300)
    tables_level(s, remote=False)
    s.sv(30, "changemap", MAP)  # the classic level between
    s.sv(ENTER + 5, "changemap", MAP_MODELS300)
    tables_level(s, remote=False)
    s.sv(30, "ps", "stat", 1, 100)  # STAT_HEALTH, once the player is in again: a player who is not dead can be saved
    s.sv(40, "register", "models", 310)  # ten entries past the 300 of the level's start
    s.sv(50, "tables", *TABLES)  # for the level the load spawns
    s.cl(1100, "save tables1")
    s.cl(1180, "load tables1")
    s.prints += [ENTERED, "Saving game...", "Loading game..."]
    s.never.append(RECONNECTED)
    s.log += [r"ev=kpnp\.level conn=\S+ server=\S+ serial=4 map=\S*gen_models300", SERVER_RESTARTED]
    s.log_count[SERVER_OPENED] = 2  # the first level's connection, and the load's
    s.log_count[CLIENT_CLOSED] = 2  # at the load, and at the end
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_tables_late() -> Scene:
    """A server that declares kp.models again with more entries after the level is loaded (host_kpnp_late, a setting of
    the host that makes the server declare a further table of the name once, with a number of its own, in the next
    tick): the table would grow and move the client's model tables under the level, so the client closes the
    connection with reason 2 and a line naming the table; it joins its own server again and plays the level on."""
    s = new_kpnp(kpnp_tables_late, twin=False)
    s.cl(40, 'set host_kpnp_late "kp.models 2048"')
    s.prints.append("kp.models declared again with 2048 entries after the level loaded")
    s.log += [CLIENT_CLOSED + r".* reason=cannot_hold "]
    return s


def part_past_table(s: Scene, index: int, player: int = 0) -> Scene:
    """from the second level on the server declares parts.wide and gives part 0 of every entity row the model index
    index, past the client's model table (host_kpnp_part, a setting of the host), and the player's model 255 as player
    when it is not 0: the client refuses the snapshot with reason 1 and a line, and joins its own server again, which
    sends the same rows"""
    s.kpnp, s.twin = True, False
    s.cl(5, f'set host_kpnp_part "{index} {player}"' if player else f'set host_kpnp_part "{index}"')
    s.sv(ENTER + 10, "changemap", MAP)
    model = player or 255
    s.prints.append(f"entity 1: model {model}, sound 0 or a part's model is past the level's tables")  # the player
    s.log += [CLIENT_CLOSED + r".* reason=protocol "]
    return s


@scene
def kpnp_part_past_table() -> Scene:
    """A part's model index one past the client's model table (256 on a classic level), through parts.wide: refused
    with reason 1 before the row reaches the frame."""
    return part_past_table(new(kpnp_part_past_table), 256)


@scene
def kpnp_part_int_max() -> Scene:
    """A part's model index of 2,147,483,647, the largest parts.wide carries: refused with reason 1 before the row
    reaches the frame."""
    return part_past_table(new(kpnp_part_int_max), 2147483647)


@scene
def kpnp_part_past_declared() -> Scene:
    """A part's model index inside the client's model table but past the entries the level declares for kp.models: the
    second level declares kp.models with 200 entries (host_kpnp_widen) and gives part 0 of every entity row the model
    index 220, and the player's model 255, which the declared entries do not hold, the model index 1. The client holds
    a part to the declared entries, not to its own table, and refuses the snapshot with reason 1 and a line."""
    s = new(kpnp_part_past_declared)
    s.cl(5, 'set host_kpnp_widen "kp.models 200"')
    return part_past_table(s, 220, player=1)


# ---- the local game over KPNP: single player and a listen server's host, whatever sv_kpnp says ----
# The local player plays every level over KPNP through the in-memory loopback, from the game's first level; only a
# cinematic (no game library runs) and a level the library refuses go back to protocol 32. These scenes have no
# twin: the local twin (play.py localtwin) compares the two protocols in a local game on the classic scenes.

CLOSED_TIMEOUT = r"ev=kpnp\.closed .*cause=timeout"  # a connection given up for silence
# a mark at the place the player was put (64, 128): the client's line and the server's, and a mark anywhere else
MARK_AT_START = r'ev=mark .*text="?{}"? .*pos=64,128,'
MARK_ELSEWHERE = r'ev=mark .*text="?{}"? .*pos=(?!64,128,)'
# a table one entry past what any client can state (KP-RFC 0003 4.5), which the library refuses to declare: the setting
# of the host that widens a table the server declares, from its next level on (kpnptables.c)
WIDEN_PAST = 'set host_kpnp_widen "kp.lightstyles 4294967296"'


def new_local(f: Callable[[], Scene], frames: int = FRAMES, settings: tuple[str, ...] = SINGLE) -> Scene:
    """a scene of the local game over KPNP described by the function's docstring: single player unless settings say
    otherwise, no protocol 32 twin, and no connection closed but normally (none for silence)"""
    s = new_kpnp(f, frames, twin=False)
    s.settings = settings
    s.log_never += [*CLOSED_NORMAL, CLOSED_TIMEOUT]
    return s


def player_at_start(s: Scene) -> None:
    """the player is put at 64, 128 on gen_rooms' floor as it enters, with gravity, and not dead (a save needs that)"""
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 64, 128, 40)
    s.sv(ENTER, "ps", "stat", STAT_HEALTH, 100)


@scene
def kpnp_local_single() -> Scene:
    """Single player (maxclients 1, sv_kpnp 0) over KPNP from the first frame: the client takes no netchan datagram on
    gen_rooms. The stub game stuffs set kpl_stuffed 1 at the player's entry, and the setting reads 1 afterwards: the
    local game runs a server's stuffed text. The game is paused and the forward key held: the player stays where it
    was put (a mark while paused shows that place, on the client and on the server), and walks once the pause ends.
    The game runs at timescale 2 for a second, then at 1 again. A save; gamemap to gen_rooms2 on the same connection
    (its kpnp.level event of serial 2); gamemap to a cinematic with gen_rooms after it (gen.cin+gen_rooms): no game
    library runs the cinematic, which the client plays over protocol 32 (the log's one protocol 32 accept), and its end
    starts gen_rooms (nextserver), which the client joins over KPNP again on the server's second connection. The load
    of the save closes that one as a restart, the client joins the loaded level on a third, and it is in the game at
    the end."""
    s = new_local(kpnp_local_single, frames=1100)
    s.p32_accepts = 1  # the cinematic
    s.home_files["video/gen.cin"] = cinematic_file(10)
    player_at_start(s)
    s.cl(5, "set kpl_stuffed 0")
    s.sv(ENTER, "stuff", "set kpl_stuffed 1\n")
    s.cl(150, "kpl_stuffed")
    s.cl(160, "pause")
    s.cl(165, "+forward")
    s.cl(190, "mark paused")
    s.cl(200, "pause")
    s.cl(230, "-forward")
    s.cl(240, "mark walked")
    s.cl(260, "set timescale 2")
    s.cl(360, "set timescale 1")
    s.cl(400, "save s1")
    s.cl(450, f"gamemap {MAP}2")
    s.cl(600, f"gamemap gen.cin+{MAP}")
    s.cl(900, "load s1")
    s.prints += ['"kpl_stuffed" is "1"', ENTERED, "Saving game...", "Loading game..."]
    s.log += [
        MARK_AT_START.format("paused"),
        MARK_ELSEWHERE.format("walked"),
        rf"ev=kpnp\.level conn=\S+ server=\S+ serial=2 map=\S*{MAP}2",
    ]
    s.log_never.append(MARK_ELSEWHERE.format("paused"))
    s.log_count[SERVER_OPENED] = 3  # the first level's, the one after the cinematic, and the load's
    s.log_count[SERVER_RESTARTED] = 2  # at the cinematic, and at the load
    s.log_count[CLIENT_CLOSED] = 3  # and at the end
    return s


@scene
def kpnp_local_listen() -> Scene:
    """A listen server for two (deathmatch 1) with sv_kpnp 0, so KPNP off for other machines: the host's player plays
    over KPNP all the same, from the first level, while a box glides (unit.svkpnp's start_matrix checks that the server
    information has no kpnp key). The console does not say that only the host can join, which it says on a level beyond
    protocol 32 alone."""
    s = new_local(kpnp_local_listen, settings=("sv_kpnp 0",))
    s.sv(0, "spawn", KPNP_FIRST, BOX, 160, 96, 0)
    s.sv(5, "glide", KPNP_FIRST, 0, 8, 0, 0, 0, 0, 18)
    s.prints.append(ENTERED)
    s.never.append("only the host can join")
    s.log_count[SERVER_OPENED] = 1
    return s


@scene
def kpnp_local_refused() -> Scene:
    """Single player: the library refuses the second level's declaration (host_kpnp_widen, a setting of the host, gives
    kp.lightstyles one entry more than any client can state, from the server's next level on). The server says KPNP is
    off for that level and closes the client's connection as a restart, keeping its slot for it: the client's next
    accept is protocol 32's, and it takes no protocol 32 datagram before it; the one slot of the game is its own again
    (the game hears ClientConnect again with no ClientDisconnect: nothing drops the slot), and the player plays
    gen_rooms2 over protocol 32 and is in the game at the end."""
    s = new_local(kpnp_local_refused, frames=400)
    s.p32_accepts = 1  # the return
    s.cl(5, WIDEN_PAST)
    s.sv(ENTER + 5, "changemap", f"{MAP}2")
    s.prints.append(ENTERED)
    s.log += [rf'ev=print msg="KPNP off: the level .*{MAP}2.* could not be declared', CLIENT_RESTARTED]
    s.log_never.append(r"ev=client\.closed .* via=(drop|reconnect)")
    s.log_count[SERVER_OPENED] = 1
    s.log_count[CLIENT_CLOSED] = 1  # the restart: the client leaves protocol 32 at the end
    return s


@scene
def kpnp_local_stall() -> Scene:
    """Single player through three stalls of the whole process (host_stall, a command of the host: the next frame's
    clock is that much later, as when a process was blocked in a long map load or in a debugger), each longer than the
    thirty seconds of silence after which KPNP gives a connection up: 31 seconds as the game's first level is loaded, 32
    at a gamemap to gen_rooms2 and 33 at the load of a save. The connections live through each (none is closed for
    silence): the client reads gen_rooms2's LEVEL on the first level's connection (its kpnp.level event of serial 2),
    the load closes that one as a restart, the client joins the loaded level on a new one, and it is in the game at the
    end."""
    s = new_local(kpnp_local_stall, frames=600)
    player_at_start(s)
    s.cl(1, "host_stall 31000")
    s.cl(150, "save st1")
    s.cl(200, f"gamemap {MAP}2")
    s.cl(200, "host_stall 32000")
    s.cl(350, "load st1")
    s.cl(350, "host_stall 33000")
    s.prints += ["host_stall 31000", "host_stall 32000", "host_stall 33000", "Saving game...", "Loading game..."]
    s.log += [rf"ev=kpnp\.level conn=\S+ server=\S+ serial=2 map=\S*{MAP}2", SERVER_RESTARTED]
    s.log_count[SERVER_OPENED] = 2  # the first level's connection, and the load's
    s.log_count[CLIENT_CLOSED] = 2  # at the load, and at the end
    return s


@scene
def kpnp_local_demo() -> Scene:
    """Single player: record writes a KPNP demo (demos/kld.kpnp) and says so, with the lines that say the original game
    cannot play it and how to record a .dm2; stop ends it. kpnpdemo.py records the scene again after that stop and
    plays the recording against the live play: a box glides and the player walks. Nothing is stuffed: a KPNP demo's
    playback does not run the server's stuffed text, so a stuffed setting would make it differ from the live play."""
    s = new_local(kpnp_local_demo, frames=400)
    s.sv(0, "spawn", FIRST, BOX, 160, 96, 0)
    s.sv(5, "glide", FIRST, 0, 4, 0, 0, 0, 0, 30)
    player_at_start(s)
    s.cl(40, "record kld")
    s.cl(100, "stop")
    for frame, command in ((200, "+forward"), (240, "-forward"), (250, "+moveright"), (280, "-moveright")):
        s.cl(frame, command)
    s.prints += [
        "This is a KPNP demo, which the original game cannot play.",
        "To record a .dm2 instead, set cl_kpnp 0, then start a map, load a save or connect again.",
        "cl_kpnp 0 turns KPNP off for online games too.",
    ]
    s.log += [r'ev=print msg="recording to \S*demos/kld\.kpnp\."', r"ev=demo\.record file=\S*kld\.kpnp"]
    return s


# ---- the client over KPNP with a movement module's modes (qcommon/kpmovecode.h): the example vehicle module ----
# The server runs the example module of tests/movecode/vehicle, which declares two movement types of its own, 16 (a car)
# and 17 (a bike), and a state record; the stub game puts the player in one with ps pm_type. The client is the server's
# local one, so it predicts with the server's own module, from the state words of each snapshot's player row.

VEHICLE_PATH = "movecode/vehicle.wasm"  # the module's file in the home folder's main folder, and the sv_movement value
PM_CAR, PM_BIKE = 16, 17  # the example module's movement types
VEHICLE_START = (64, 128, 40)  # where the player is put in the vehicle (kpnp_player's place)
DRIVE_FRAMES = 360  # the host frames of a scene that drives once from frame 140
# a line the client prints with cl_showmiss 1 (client/cl_pred.c), as the structured log holds it: a print's record
PREDICTION_MISSED = r'ev=print msg="prediction miss on \d+: '


def with_vehicle(s: Scene) -> None:
    """the server runs the example vehicle module: its file in the home folder and sv_movement naming it, one of the
    scene's settings, so that it is set before the game starts, which is when the server reads it. The server's console
    names the module it loaded, no step of it fails on either side (movelevel's line), and the client predicts"""
    data = modfile.vehicle_bytes()
    s.settings += (f"sv_movement {VEHICLE_PATH}",)
    s.home_files[VEHICLE_PATH] = data
    s.prints.append(f"Movement module {VEHICLE_PATH} loaded ({len(data)} bytes, SHA-256 {modfile.sha256_hex(data)})")
    s.never += ["Movement module: a step failed", "No movement prediction for this level"]


def in_vehicle(s: Scene, mode: int, origin: tuple[float, float, float]) -> None:
    """the stub game puts the player in the module's movement type mode at origin, with gravity, from server frame
    ENTER of the scene's map so far"""
    s.sv(ENTER, "ps", "pm_type", mode)
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", *origin)


def drive(s: Scene, start: int) -> None:
    """the player drives from host frame start: throttle (forward), a turn to the left and one to the right (the side
    keys steer), the throttle let go, then back held, which brakes and then reverses, until 165 frames after start"""
    for offset, command in (
        (0, "+forward"), (30, "+moveleft"), (55, "-moveleft"), (56, "+moveright"), (80, "-moveright"),
        (100, "-forward"), (105, "+back"), (165, "-back"),
    ):  # fmt: skip
        s.cl(start + offset, command)


def vehicle_drive(f: Callable[[], Scene], mode: int) -> Scene:
    """a scene f in which the player drives in the movement type mode from kpnp_player's place, with cl_showmiss on
    after the placement (a placement is not a miss): the prediction misses nothing"""
    s = new_kpnp(f, frames=DRIVE_FRAMES)
    with_vehicle(s)
    in_vehicle(s, mode, VEHICLE_START)
    s.cl(130, "set cl_showmiss 1")
    drive(s, 140)
    s.never.append("prediction miss")
    return s


@scene
def kpnp_vehicle() -> Scene:
    """A movement module's own movement type over KPNP: the server runs the example vehicle module, the stub game puts
    the player in its car (movement type 16) where kpnp_player stands, and the player drives within the room: throttle,
    a turn to each side, the brake, then reverse. The module keeps a state record from step to step; each snapshot's
    player row carries its words after the movement values, the client predicts each command with the module from
    them, and the server's snapshots confirm it: the prediction misses nothing. The twin is the local protocol 32
    client, whose frames take the record the server kept with the last frame it sent it."""
    return vehicle_drive(kpnp_vehicle, PM_CAR)


@scene
def kpnp_vehicle_withheld() -> Scene:
    """The state record is what the prediction needs: the player drives in the car on the first level, then from the
    second level on the server declares none of the player's state words (host_kpnp_nostate, a setting of the host
    read when a level's classes are declared) while its module still keeps the record. On the second level the player
    drives as in kpnp_vehicle; the client, whose player row is cleared at each read and so holds nothing of the first
    level's, predicts each command from a record of zeros and misses: the structured log holds the line cl_showmiss
    prints. No twin: protocol 32 carries the record the server kept."""
    s = new_kpnp(kpnp_vehicle_withheld, frames=580, twin=False)
    with_vehicle(s)
    in_vehicle(s, PM_CAR, VEHICLE_START)
    s.cl(5, "set host_kpnp_nostate 1")
    s.cl(140, "+forward")
    s.cl(180, "-forward")
    s.sv(ENTER + 10, "changemap", MAP)
    in_vehicle(s, PM_CAR, VEHICLE_START)  # (the second level's lines)
    s.cl(350, "set cl_showmiss 1")  # after the player is placed on the second level: a placement is not a miss
    drive(s, 360)
    s.log.append(PREDICTION_MISSED)
    return s


@scene
def kpnp_wide_vehicle() -> Scene:
    """The example vehicle module on a wide level: the server runs it on gen_wide (kp.movecode.wide), the stub game puts
    the player in the car (movement type 16) at x = 3,950 of the corridor, as kpnp_wide_walk, and the player drives
    forward past 4,096 units, where protocol 32's 16-bit position ends. The module steps the 32-bit position and keeps
    its state record, the snapshots carry both, and the client's prediction misses nothing. The last frame holds the
    position past 16 bits (pmw=)."""
    s = new_wide(kpnp_wide_vehicle, frames=500)
    with_vehicle(s)
    in_vehicle(s, PM_CAR, (3950, 128, 40))
    s.cl(130, "set cl_showmiss 1")  # after the player is placed: a placement is not a miss
    s.cl(140, "+forward")
    s.cl(450, "-forward")
    s.never.append("prediction miss")
    s.last_frame_text = " pmw="
    return s


@scene
def kpnp_vehicle_bike() -> Scene:
    """The example vehicle module's second movement type over KPNP: as kpnp_vehicle, with the player on its bike
    (movement type 17), whose state record holds its lean too. The client's prediction misses nothing, and the twin is
    the local protocol 32 client."""
    return vehicle_drive(kpnp_vehicle_bike, PM_BIKE)


@scene
def kpnp_vehicle_bike_chase() -> Scene:
    """kpnp_vehicle_bike in the chase camera (PMF_CHASECAM): the camera follows the predicted origin, and the player's
    own model is drawn there, turned to the predicted view's yaw. The client's prediction misses nothing."""
    s = vehicle_drive(kpnp_vehicle_bike_chase, PM_BIKE)
    s.sv(ENTER, "ps", "pm_flags", PMF_CHASECAM)
    return s


# a floor, a ramp that rises 64 units over x 256 to 512, a platform from there on and walls: x 0 to 1,280, y 0 to 256
MAP_RAMP = "gen_ramp"


@scene
def kpnp_vehicle_oriented() -> Scene:
    """The example vehicle module's body is swept as a box turned with the vehicle (kp_trace_oriented), so the bike
    drives up a ramp whose crest meets the side of a separate platform brush, over the crest onto the platform, and
    through a turn to the left that brings its body against the wall: the server runs the module over KPNP and the
    local client predicts every command with it, through the oriented sweeps of its own world (the snapshot's
    entities and the map). The prediction misses nothing: cl_showmiss is on after the placement, as in
    kpnp_vehicle, and no line of it may appear. The twin is the local protocol 32 client, which predicts with the
    module and its oriented sweeps too. The prints pin where the view is (viewpos): on the floor at the start, on the
    platform past the crest in the turn, and at the wall twice, 40 frames apart, where the bike has stopped; on the
    platform the view is 64 units higher, the platform's height."""
    s = new_kpnp(kpnp_vehicle_oriented, frames=620)
    s.map = MAP_RAMP
    with_vehicle(s)
    in_vehicle(s, PM_BIKE, VEHICLE_START)
    s.cl(130, "set cl_showmiss 1")
    for frame, command in (
        (135, "viewpos"),
        (140, "+forward"),
        (360, "+moveleft"),
        (400, "viewpos"),
        (470, "-moveleft"),
        (500, "-forward"),
    ):
        s.cl(frame, command)
    s.cl(560, "viewpos")
    s.cl(600, "viewpos")
    s.prints += ["(64 128 64) : 0", "(1068 148 128) : 0", "(1249 197 128) : 0"]
    s.never.append("prediction miss")
    return s


# ---- an entity's direction over KPNP (game/kp_entity.h) ----
# The stub game looks the extension up from a scene line as the level spawns (sv 0 enttable), so that the level declares
# every group's fields, the direction's among them, and sets a direction with its dir line. The client lists the scene's
# entries of an entity with host_parts (tests/host/client.c). A custom player's own parts turn by the direction: its
# yaw, and a third of its pitch; a part that holds a server model (7) keeps the entity's angles. The generated data has
# no player model, so the own parts draw nothing here; the money bag (RF2_MONEYBAG), an entry of its own (part -3) drawn
# at the own parts' angles pitched 30 degrees more, shows them.

SERVER_ANGLES = "0.0,45.0,0.0"  # the entity's angles in the scenes below
BAG_PITCH = 30  # the money bag's pitch above the own parts', and the attached model's above its group's


def parts_lines(entity: int, own: tuple[float, float], server: str = SERVER_ANGLES) -> list[str]:
    """what host_parts prints for a custom player's entity with a money bag: the bag at the own parts' angles own
    (pitch, yaw) pitched BAG_PITCH degrees more, part 7 (a server model) at the angles server, both at frame 0, then the
    end"""
    bag = f"{own[0] + BAG_PITCH:.1f},{own[1]:.1f},0.0"
    return [
        f"host_parts {entity} part -3 angles {bag} frame 0",
        f"host_parts {entity} part 7 angles {server} frame 0",
        f"host_parts {entity} end",
    ]


def direction_level(s: Scene, k: int, *, clear: bool, yaw: int = 90, pitch: int = 30) -> None:
    """the lines of a level of the direction scenes: the level looks the extension up, entity k is drawn as a custom
    player (model 255) with a money bag and a server model in part 7, turned to 45 degrees; entity k + 1 is a plain
    model turned the same way. At server frame 12 both are given the direction yaw, pitch; with clear, entity k loses
    it at frame 18"""
    s.sv(0, "enttable")
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    s.sv(0, "set", k, "model", 255)
    s.sv(0, "set", k, "angles", 0, 45, 0)
    s.sv(0, "set", k, "renderfx2", 256)
    s.sv(0, "set", k, "part", 7, TWOBOX, 0)
    s.sv(0, "spawn", k + 1, BOX, 200, 160, 0)
    s.sv(0, "set", k + 1, "angles", 0, 45, 0)
    s.sv(12, "dir", k, yaw, pitch)
    s.sv(12, "dir", k + 1, yaw, pitch)
    if clear:
        s.sv(18, "dir", k, "clear")


@scene
def kpnp_direction() -> Scene:
    """An entity's direction over KPNP (the stub game looks the extension up as the level spawns, so that the level
    declares the direction's fields): a second player entity, drawn as a custom player (model 255) with a money bag
    and a server model in part 7 and turned to 45 degrees, is given the direction yaw 90, pitch 30 with dir and turned
    to 50 degrees in the same frame. host_parts lists its entries of the scene: before the direction, the money bag
    (at the own parts' angles, pitched 30 degrees more) and part 7 are at the entity's angles (30, 45, 0 and 0, 45, 0);
    with it, the own parts take the direction's yaw and a third of its pitch (the bag 40, 90, 0) and part 7, the server
    model, keeps the entity's angles (0, 50, 0); after dir clear both are at the entity's angles again (30, 50, 0 and
    0, 50, 0). A plain model given the same direction is listed with the entity's angles throughout (the direction
    turns a player's own parts only). No twin: protocol 32 sends no direction."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_direction, twin=False)
    direction_level(s, k, clear=True)
    s.sv(12, "set", k, "angles", 0, 50, 0)  # with the direction, so that no two samples print the same lines
    turned = "0.0,50.0,0.0"
    plain = f"host_parts {k + 1} part -1 angles {SERVER_ANGLES} frame 0"
    samples = ((70, (0, 45), SERVER_ANGLES), (120, (10, 90), turned), (190, (0, 50), turned))
    for frame, own, server in samples:
        s.cl(frame, f"host_parts {k}")
        s.cl(frame, f"host_parts {k + 1}")
        s.prints += parts_lines(k, own, server)
    s.prints += [plain, f"host_parts {k + 1} end"]
    s.never.append(f"host_parts {k + 1} part -1 angles 10.0")  # the plain model never takes the direction
    s.log_never += CLOSED_NORMAL
    return s


@scene
def p32_player_server_part() -> Scene:
    """kpnp_direction's level for a protocol 32 client: the custom player with a money bag and a server model in part 7
    is drawn by its own models alone, as protocol 32 always drew it, so host_parts lists the bag and no part 7; the
    direction is never sent, so the bag stays at the entity's angles."""
    k = FIRST
    s = new(p32_player_server_part)
    s.localtwin = False  # over KPNP the server model in part 7 is drawn, and the direction turns the bag
    direction_level(s, k, clear=False)
    s.cl(120, f"host_parts {k}")
    s.prints += [f"host_parts {k} part -3 angles {BAG_PITCH:.1f},45.0,0.0 frame 0", f"host_parts {k} end"]
    s.never.append(f"host_parts {k} part 7")
    return s


@scene
def kpnp_direction_hostile() -> Scene:
    """kpnp_direction's first level, then a second level whose server declares KP_direction.y and .x as reals
    (host_kpnp_dirreal, a setting of the host read when a level's classes are declared, as host_kpnp_part is) and stages
    1e30, 400 and -400 in turn in every snapshot, with the direction set: no angle holds them (a real is read as a
    direction only from -360 to 360), libkpnp's server refuses NaN and infinities, and a client takes them as no
    direction. On the first level, which declares angles, the own parts show the direction (the money bag at 40, 90,
    0). On the second the direction the game sets, yaw 60, pitch 20, never reaches a drawn part: host_parts lists the
    own parts at the entity's angles (the bag at 30, 45, 0) in every snapshot of the rotation (never at 40 or -40
    degrees, which 400 and -400 would give if they were taken a turn away), and the connection stays (a print of the
    last frames arrives and the client is in the game at the end). No twin: protocol 32 sends no direction."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_direction_hostile, frames=560, twin=False)
    s.cl(5, "set host_kpnp_dirreal 1")
    direction_level(s, k, clear=False)
    s.cl(150, f"host_parts {k}")
    s.prints += parts_lines(k, (10, 90))
    s.sv(ENTER + 10, "changemap", MAP)
    direction_level(s, k, clear=False, yaw=60, pitch=20)  # (the second level's lines)
    for frame in (440, 460, 480, 500):
        s.cl(frame, f"host_parts {k}")
    s.prints += parts_lines(k, (0, 45))
    # where the bag would be if the server sent the game's direction (host_kpnp_dirreal not in force), and if the client
    # took 400 or -400 as 40 or -40 degrees
    s.never += [
        f"host_parts {k} part -3 angles 36.7,60.0",
        f"host_parts {k} part -3 angles 43.3,40.0",
        f"host_parts {k} part -3 angles 16.7,-40.0",
    ]
    s.log_never += CLOSED_NORMAL
    return s


# a floor, a kerb 6 units high across the path at x 320, a deck 6 high from x 400 to a ledge at 720, a beam across the
# path at x 1,024 (its underside 80 above the floor, its top 96) and the end wall at 1,280; y 0 to 256: kerb.py of
# tests/replay/gen
MAP_KERB = "gen_kerb"


@scene
def kpnp_vehicle_sphere() -> Scene:
    """The example vehicle module's wheels are spheres swept down (kp_trace_sphere) and its rider's head is a sphere
    swept along each step: on gen_kerb the bike rides at full throttle over a kerb lower than its wheels, up onto the
    deck, along it and off its ledge, then into a beam whose underside is above the body's box and below the head, at
    speed: the head meets the beam's face and the module crashes the bike there, short of the beam, where the body
    alone would have passed under it, and holds it a second: the throttle is let go and back is held during the hold,
    and the bike does not move until the hold ends, then reverses. The server runs the module over KPNP and the local
    client predicts every command with it, through the sphere sweeps of its own world: the prediction misses nothing,
    through the kerb, the ledge, the crash and the reverse (cl_showmiss is on after the placement, as in kpnp_vehicle,
    and no line of it may appear). The twin is the local protocol 32 client, which predicts with the module and its
    sphere sweeps too. viewpos pins where the view is: at the foot, before the throttle; on the deck (6 units higher);
    past the ledge, back on the floor; stopped short of the beam, the beam's face a head's radius ahead; during the
    hold, back held, at the same place; and after the hold, back still held, farther from the beam."""
    s = new_kpnp(kpnp_vehicle_sphere, frames=580)
    s.map = MAP_KERB
    with_vehicle(s)
    in_vehicle(s, PM_BIKE, VEHICLE_START)
    s.cl(130, "set cl_showmiss 1")
    for frame, command in (
        (135, "viewpos"),  # at the foot
        (140, "+forward"),
        (290, "viewpos"),  # on the deck
        (360, "viewpos"),  # past the ledge
        (400, "viewpos"),  # stopped short of the beam (the crash is about 250 frames after the throttle)
        (405, "-forward"),
        (410, "+back"),
        (460, "viewpos"),  # held, back held: at the stop (the hold is 100 frames)
        (540, "viewpos"),  # after the hold, back still held: reversed, a smaller x
        (550, "-back"),
    ):
        s.cl(frame, command)
    # the foot, the deck, past the ledge, the stop (12 short of the beam at x 1,024; in the hold too), reversed
    s.prints += ["(64 128 64) : 0", "(464 128 70) : 0", "(829 128 64) : 0", "(1012 128 64) : 0", "(993 128 64) : 0"]
    s.never.append("prediction miss")
    return s


# ---- an entity's own shape over KPNP (game/kp_entity.h) ----
# The stub game looks the extension up from a scene line as the level spawns (sv 0 enttable), so that the level declares
# every group's fields, the shape's among them, and gives an entity a shape with its eshape line. The entities are made
# with the stub game's shape verb (a solid box: the upright box the entity collides as without a shape, and the one a
# protocol 32 client predicts with), set with a model and angles, and then given the shape. The engine's own Pmove walks
# the player into them from the room's west end, one trip for each lane: the player is put at x 48 and walks forward for
# 1.6 seconds (the end wall of the room is at x 256). A turned or off-centre shape stops the player where the upright
# box would not, or lets it by where the upright box would stop it. Every figure below is the shape's geometry worked
# out by hand (the player's box is 32 wide and 72 high, its view 36 above its origin, which rests at z 24; a stop is a
# hair short of the face, and the position is truncated to an eighth, so a face at 144 gives an origin of 127.875 and
# viewpos 127).

SHAPE_TRIP = 24  # the server frames from the start of a trip to the next (a server frame is 10 host frames)
SHAPE_START = 48  # the x the player is put at


def shape_entity(s: Scene, k: int, origin: tuple[int, int, int], model: str, upright: tuple[int, ...]) -> None:
    """entity k, a solid box (upright: its six mins and maxs) at origin and drawn with model, from server frame 0"""
    s.sv(0, "shape", k, "bbox", *origin, 0, *upright)
    s.sv(0, "set", k, "model", model)


def shape_level(s: Scene) -> None:
    """the level of the shape scenes: the level looks the extension up and has four shaped entities in the first room,
    each in its own strip of y so that no lane passes another's"""
    s.sv(0, "enttable")
    # 4: a box turned about its forward axis, rolled 30.1 degrees (positive roll raises the right side, so the left side
    # is lowered), whose shape is off-centre, y 0 to 32 in its own frame, 84 above the floor; drawn as the two-box
    # model rolled the same way. Rolled, the box's left end comes down to 68: past the player's head (72) except in a
    # strip of y 20.8 to 30 left of the origin, which only the lowered end reaches. Unrolled, centred or rolled the
    # other way, no part of it comes below 84
    shape_entity(s, KPNP_FIRST, (160, 120, 84), TWOBOX, (-16, -16, 0, 16, 16, 24))
    s.sv(0, "set", KPNP_FIRST, "angles", 0, 0, 30.1)
    s.sv(0, "eshape", KPNP_FIRST, "box", -16, 0, 0, 16, 32, 24)
    # 5: a ball of radius 24 centred 94 above the floor: its lowest point is 70, and it reaches below the head (72) only
    # within 9.6 of its axis; its box (24 each way) reaches the head within the box's 24
    shape_entity(s, KPNP_FIRST + 1, (160, 200, 94), BALL, (-24, -24, -24, 24, 24, 24))
    s.sv(0, "eshape", KPNP_FIRST + 1, "ball", 0, 0, 0, 24)
    # 6: a ball of radius 24 centred at 36, which the player's front meets at its extreme point
    shape_entity(s, KPNP_FIRST + 2, (100, 188, 36), BALL, (-24, -24, -24, 24, 24, 24))
    s.sv(0, "eshape", KPNP_FIRST + 2, "ball", 0, 0, 0, 24)
    # 7: a box 32 square turned 45 degrees about the vertical, whose upright box is 32 square: the player's corner
    # slides along its face
    shape_entity(s, KPNP_FIRST + 3, (160, 52, 8), TWOBOX, (-16, -16, -8, 16, 16, 40))
    s.sv(0, "set", KPNP_FIRST + 3, "angles", 0, 45, 0)
    s.sv(0, "eshape", KPNP_FIRST + 3, "box", -16, -16, -8, 16, 16, 40)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)


def shape_trip(s: Scene, n: int, y: int, view: str | None) -> None:
    """trip n of a shape scene (from 0): the player is put at x 48, y y, on its feet by 0.3 seconds, with cl_showmiss on
    from then (a placement is not a miss), walks forward from 0.5 seconds for 1.6 seconds, and viewpos (view, when
    given, is the line it prints) is read while it still walks, as it stands against what stopped it"""
    start = ENTER + SHAPE_TRIP * n
    host = 10 * start
    s.sv(start, "ps", "origin", SHAPE_START, y, 40)
    s.cl(host + 30, "set cl_showmiss 1")
    s.cl(host + 50, "+forward")
    s.cl(host + 210, "viewpos")
    s.cl(host + 215, "-forward")
    s.cl(host + 225, "set cl_showmiss 0")
    if view:
        s.prints.append(view)


# the trips of kpnp_entity_shape: the lane's y and what the view reads there (x, y, 60: view 36 above the origin at 24)
SHAPE_TRIPS = (
    (145, "(127 145 60) : 0"),  # 4's lowered end: stopped by its end face at 144 (the upright box is 84 up: free)
    (95, "(231 95 60) : 0"),  # beside it on the raised side: free past it, to the door's face at x 248
    (232, "(282 232 60) : 0"),  # under 5's rounded bottom, past its axis by 32: free (its box reaches the head)
    (188, "(59 188 60) : 0"),  # head on to 6: stopped by its extreme point at 76 (a hair short of 60)
    (28, "(273 -2 60) : 0"),  # 7: slides along its face to the right and walks on past it; its box stops it at x 127
)


@scene
def kpnp_entity_shape() -> Scene:
    """An entity's own shape over KPNP (the stub game looks the extension up as the level spawns, so that the level
    declares the shape's fields, and gives four entities a shape with eshape): the client walks the engine's Pmove into
    each, and predicts with the shape the snapshot carries. The first entity is a box rolled 30.1 degrees (a visible
    model, drawn rolled the same way) whose shape is off-centre, y 0 to 32 in its own frame, 84 above the floor, so that
    its raised side and its lowered side differ: rolled, its lowered left end comes down to 68 and meets the head of a
    player who walks into it on that side (the view stops at the end face, x 127); on the raised side, where an unrolled
    or centred box, or one rolled the other way, would block, or where nothing holds it, the player walks by to the
    door's face (x 231; gen_rooms' walls have no brushes, only its floor and door do). A ball whose lowest point is 70
    lets the player by under its rounded side where its box (24 each way) would stop the head, and stops it head on at
    its extreme point; a box turned 45 degrees about the vertical (an angle 16 bits hold exactly, where 30.1 is not)
    slides the player along its face to the right and lets it walk on past, where its upright box stops it at x 127.
    Every trip's view is pinned (viewpos), the client predicts without a miss on every trip, and no line of the log
    shows one (cl_showmiss is on while the player walks). The prints are worked out from the shapes; the picture shows
    the first entity's model rolled and the client against it. No twin: protocol 32 predicts the upright box."""
    s = new_kpnp(kpnp_entity_shape, frames=10 * (ENTER + SHAPE_TRIP * len(SHAPE_TRIPS)) + 40, twin=False)
    shape_level(s)
    for n, (y, view) in enumerate(SHAPE_TRIPS):
        shape_trip(s, n, y, view)
    # the client holds each shape as the game set it (a ball as its cube)
    s.state += [" shape=1,-16,0,0,16,32,24", " shape=2,-24,-24,-24,24,24,24", " shape=1,-16,-16,-8,16,16,40"]
    s.never.append("prediction miss")
    s.log_never += CLOSED_NORMAL
    return s


@scene
def p32_entity_shape() -> Scene:
    """A protocol 32 client on kpnp_entity_shape's level: it is sent the upright box (the entity's packed solid) of each
    entity, and predicts with it. It walks into the first entity's lowered end, where the server's shape stops its head
    and the upright box, 84 up, does not, and along the turned box's face: the server's snapshots correct it, and
    the structured log holds the prediction misses cl_showmiss prints (the expected behaviour: the shape is the server's
    and the KPNP clients'). The protocol 32 client is sent no more than it was before shapes."""
    s = new(p32_entity_shape, frames=10 * (ENTER + SHAPE_TRIP * 2) + 40)
    s.localtwin = False  # over KPNP the client predicts with the shape and misses nothing
    shape_level(s)
    shape_trip(s, 0, SHAPE_TRIPS[0][0], None)
    shape_trip(s, 1, SHAPE_TRIPS[4][0], None)
    s.log.append(PREDICTION_MISSED)
    return s


# the capsule of kpnp_entity_capsule lies across the lane in the plane x 160. Its entity is at y 158, z 100, rolled 90
# degrees, which takes a point (0, ey, ez) of its own frame to y + ez, z - ey. Its ends (0, -44, -40) and (0, 16, 40)
# are so at y 118, z 144 (the raised end) and y 198, z 84 (the lowered end). With the radius 20 its bounds are x -20
# to 20, y -64 to 36, z -60 to 60 in its own frame, and y 98 to 218, z 64 to 164 in the level. The upright box holds
# those: 64 each way in x and y (a packed box is square) and z 60 to 164, so it reaches below the head (72) on lane 232
CAPSULE_ORIGIN = (160, 158, 100)
CAPSULE_UPRIGHT = (-64, -64, -40, 64, 64, 64)

# the trips of kpnp_entity_capsule: the lane's y and what the view reads there (x, y, 60). Seen along the lane the
# player is a box from y - 16 to y + 16 and from the floor to 72. Where its nearest point is d from the segment, with d
# below 20, its front meets the capsule sqrt (20 * 20 - d * d) short of the capsule's plane, x 160
CAPSULE_TRIPS: tuple[tuple[int, str | None], ...] = (
    # lane 232: the face's top corner nearest the lowered end is at y 216, z 72: 18 beside and 12 below the end's centre
    # (198, 84), so sqrt (18 * 18 + 12 * 12) = 21.6 from it, past the radius 20. It walks by at full speed, from rest at
    # x 48 to x 277. The capsule's bounds (y to 218, z from 64) would stop it
    (232, "(277 232 60) : 0"),
    # lane 198: the lowered end's centre is right above the box's top, 12 from it, and no other point of the segment is
    # nearer. The front meets the end sqrt (20 * 20 - 12 * 12) = 16 short of x 160, at x 144, so the origin stops a hair
    # short of 128 and the view reads 127, as for a face at 144 in the shape scene
    (198, "(127 198 60) : 0"),
    # lane 168: the box's top corner at y 184, z 72 is 0.6 * 14 + 0.8 * 12 = 18 from the segment, 4 along it from the
    # lowered end: it meets the capsule's sloping side, which turns it aside to the right. A slide's end is not worked
    # out by hand, so no view is pinned: the trip must predict without a miss
    (168, None),
)


@scene
def kpnp_entity_capsule() -> Scene:
    """An entity's capsule over KPNP (eshape ENT capsule: the level declares the shape's thirteen fields): a capsule
    lying across the lane, rolled 90 degrees with its own ends at y -44, z -40 and y 16, z 40, radius 20, so that it
    runs from the raised end (118, 144) to the lowered end (198, 84) in the lane's y and z, centred on x 160. The client
    walks the engine's Pmove into it three times: past the lowered end's rounded side, where its bounds (and the upright
    box the entity packs) would stop the head; head on under that end, whose underside stops its front 16 short of the
    capsule's plane (x 144); and into its sloping side beside that end, which turns it aside (no view pinned). The two
    pinned views are worked out from the capsule (CAPSULE_TRIPS), the client's shape line holds kind 3 with its ends,
    and it predicts without a miss (cl_showmiss is on while the player walks). No twin: protocol 32 predicts the
    upright box."""
    s = new_kpnp(kpnp_entity_capsule, frames=10 * (ENTER + SHAPE_TRIP * len(CAPSULE_TRIPS)) + 40, twin=False)
    s.sv(0, "enttable")
    shape_entity(s, KPNP_FIRST, CAPSULE_ORIGIN, TWOBOX, CAPSULE_UPRIGHT)
    s.sv(0, "set", KPNP_FIRST, "angles", 0, 0, 90)
    s.sv(0, "eshape", KPNP_FIRST, "capsule", 0, -44, -40, 0, 16, 40, 20)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    for n, (y, view) in enumerate(CAPSULE_TRIPS):
        shape_trip(s, n, y, view)
    s.state.append(" shape=3,-20,-64,-60,20,36,60,0,-44,-40,0,16,40")
    s.never.append("prediction miss")
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_vehicle_shape() -> Scene:
    """The example vehicle module against shapes. On the first level the bike rides at full throttle along the room, in
    the lane 30 to the left of a box rolled 30 degrees that hangs 92 above the floor, whose shape is off-centre (y 0 to
    32 in its own frame; the entity's own upright box is 8 each way and 24 high, and lies beside the lane): the shape's
    lowered left end comes down to 76, above the body's top (72) and into the rider's head (a sphere of 12 centred 64
    above the origin, so from 76 to 100). The body passes under; the head meets the end face at x 220 and the bike stops
    with its origin 12 short of it (viewpos 208, twice: the module crashes the bike there and holds it, and it is still
    there while the throttle stays down). The upright box would not have been in the head's way. On the second level
    the bike rides at a plate lying on its side, 256 long, 32 high and 16 thick, turned 30 degrees about the vertical
    and rolled 90, hanging 56 above the floor, whose 16 of thickness lie on the lane's side and whose near end reaches
    into the lane: the body's front corner meets the plate's face near that end and the module crashes the bike there,
    its origin at x 94 (viewpos 94, twice), where the plate's upright box (8 each way and 32 high about its middle)
    would have let it ride on to x 198. Both prints are worked out from the shapes. The client predicts with the module
    through the shapes of its own world and misses nothing on either level (cl_showmiss is on from each placement to
    the end of its drive). No twin: protocol 32 sends the upright box."""
    s = new_kpnp(kpnp_vehicle_shape, frames=900, twin=False)
    with_vehicle(s)
    s.sv(0, "enttable")
    shape_entity(s, KPNP_FIRST, (236, 98, 92), TWOBOX, (-8, -8, 0, 8, 8, 24))
    s.sv(0, "set", KPNP_FIRST, "angles", 0, 0, 30)
    s.sv(0, "eshape", KPNP_FIRST, "box", -16, 0, 0, 16, 32, 24)
    in_vehicle(s, PM_BIKE, VEHICLE_START)
    s.cl(130, "set cl_showmiss 1")
    for frame, command in ((140, "+forward"), (300, "viewpos"), (340, "viewpos"), (345, "-forward")):
        s.cl(frame, command)
    s.cl(350, "set cl_showmiss 0")  # the next placement is not a miss
    s.sv(40, "changemap", MAP)
    s.sv(0, "enttable")  # (the second level's lines)
    shape_entity(s, KPNP_FIRST, (230, 150, 56), TWOBOX, (-8, -8, -16, 8, 8, 16))
    s.sv(0, "set", KPNP_FIRST, "angles", 0, 30, 90)
    s.sv(0, "eshape", KPNP_FIRST, "box", -128, -16, 0, 128, 16, 16)
    in_vehicle(s, PM_BIKE, VEHICLE_START)
    s.cl(550, "set cl_showmiss 1")
    for frame, command in ((560, "+forward"), (800, "viewpos"), (840, "viewpos"), (845, "-forward")):
        s.cl(frame, command)
    s.prints += ["(208 128 64) : 0", "(94 128 64) : 0"]
    s.never.append("prediction miss")
    return s


def shape_hostile(f: Callable[[], Scene], setting: int) -> Scene:
    """a scene f whose level the server declares with host_kpnp_shapereal set to setting before the game starts (a
    setting of the host, read when a level's classes are declared and as each shape is staged): a box 48 square whose
    shape is the same box (so that the server stops the player where the client's packed box does) at x 160"""
    s = new_kpnp(f, frames=560, twin=False)
    s.settings = (f"host_kpnp_shapereal {setting}",)
    s.sv(0, "enttable")
    shape_entity(s, KPNP_FIRST, (160, 60, 8), TWOBOX, (-24, -24, -8, 24, 24, 40))
    s.sv(0, "eshape", KPNP_FIRST, "box", -24, -24, -8, 24, 24, 40)
    return s


@scene
def kpnp_shape_hostile() -> Scene:
    """A server that declares the shape's twelve lengths as reals (host_kpnp_shapereal 1, wrapping MSG_KpnpShapeRow as
    kpnp_direction_hostile does the direction's row) and stages in turn, in every snapshot, a box of 1e30 each way, a
    box of 5000 each way, a ball whose cube has unequal sides, a box with no thickness in z, a shape of kind 9, a
    capsule whose margins differ (its ends lie 4 either way along x from the centre of a cube 8 each way, so that the
    margin is 4 along x and 8 along y and z) and a capsule whose ends lie 1/16 apart on every axis with equal margins
    (libkpnp's server refuses NaN and infinities: those are unit and fuzz cases). The entity's own shape is a box the
    size of its upright box. The client takes none of them as a shape: it predicts the packed box, the player walks at
    it and stops 16 short of its face (x 119: a shape of 5000, 1e30 or a ball's cube would stop it elsewhere or leave
    it inside), with no prediction miss, and the connection stays (the client is in the game at the end). No twin:
    protocol 32 sends no shape."""
    s = shape_hostile(kpnp_shape_hostile, 1)
    s.sv(ENTER, "ps", "pm_type", "normal")  # the player walks at the box from x 48 along its middle
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", SHAPE_START, 60, 40)
    s.cl(130, "set cl_showmiss 1")
    for frame, command in ((140, "+forward"), (300, "viewpos"), (305, "-forward")):
        s.cl(frame, command)
    s.prints.append("(119 60 60) : 0")
    s.state_never += [" shape=1,", " shape=2,", " shape=3,"]  # none of the rows is taken as a shape
    s.never.append("prediction miss")
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_shape_hostile_kind() -> Scene:
    """A server that declares KP_shape.kind as a real (host_kpnp_shapereal 2) and stages 300 in it: no byte holds
    it, so libkpnp's client cannot hold the snapshot and the client closes the connection with reason 7 (cannot hold),
    never reason 1 (protocol), with the line the client prints for a value it cannot hold. The setting is changed back
    after the close, the entity's own kind (a whole value, which the byte holds) is staged from then on, and the client,
    which joins its own server again, is in the game at the end (no twin)."""
    s = shape_hostile(kpnp_shape_hostile_kind, 2)
    s.cl(60, "set host_kpnp_shapereal 0")  # after the first close
    s.prints.append("a snapshot holds a value this client cannot")
    s.log += [CLIENT_CLOSED + r".* reason=cannot_hold "]
    s.log_never += [r"ev=kpnp\.closed .*reason=protocol"]
    s.state.append(" shape=1,-24,-24,-8,24,24,40")  # after the rejoin, the entity's own box (300 was never held)
    return s


# ---- an entity's part layout over KPNP (game/kp_entity.h) ----
# The stub game looks the extension up from a scene line as the level spawns (sv 0 enttable), defines the level's
# layouts with partlayout lines (sv 0 partlayout L PARTS TURN YF PF YMIN YMAX PMIN PMAX PX PY PZ OX OY OZ FRULE FRAME, a
# group appended to layout L) and gives an entity its layout number with elayout. The client lists the scene's entries
# of an entity with host_parts N origin (tests/host/client.c): the part's number as KP_SceneEntity gives it (the
# entity's own model -1, the attached money bag -3), its origin and angles in tenths and the frame it is drawn at. The
# generated data has no player model, so a custom player (model 255) draws only its attached model and the server models
# in its parts.
#
# The expected lines come from the pose game/kp_entity.h defines ("The pose"), worked out below by Body.draw
# from the same groups the scene lines send. For an entity drawn at origin O with angles A and the frame E of
# AngleVectors (pitch, yaw, -roll) (x forward, y left, z up), scale 0 (the model neither grown nor lifted):
# - the local turn of a group that turns by the direction: the direction's forward vector, along E's axes as (f, l, u):
#   y = atan2 (l, f), p = -atan2 (u, sqrt (f * f + l * l)); then y = clamp (yaw factor * y) and
#   p = clamp (pitch factor * p) within the group's clamps.
#   A group that turns as the entity, or has no direction to turn by, has no turn
# - the group's frame G: the axes of the model angles (p, y, 0) taken along E's axes; its angles are G's model angles
# - the group's origin: O + E (pivot + offset) - G pivot; with no turn O + E offset, and the angles are A
# - the frame: the entity's, or the group's fixed frame; the attached model is always drawn at frame 0
# The client's own drawing of a custom player: its attached model turns by the direction with a factor of 1 on the yaw
# and a third on the pitch (no pivot, no offset) and is pitched 30 degrees more; its server models keep the entity's
# angles at frame 0. The attached model's offset (-18 forward, 14 up, -4 right, along the angles of the group when the
# group turned by a direction, else the entity's own) lies on top of its group's origin.

Vec = tuple[float, float, float]
Axes = tuple[Vec, Vec, Vec]  # forward, left, up
PART_WHOLE, PART_BAG = -1, -3  # the part numbers host_parts prints for an entity's own model and its attached model
BIT_MODEL, BIT_ATTACHED = 1 << 8, 1 << 9  # a group's part mask: the entity's own model, the attached models
PITCH_SHARE = 1 / 3  # the share of the direction's pitch the client's own drawing gives a custom player's parts
LEVEL_EPSILON = 1e-6  # the square of a forward axis's level length below which the axis is vertical
HALF_TURN, FULL_TURN = 180, 360
TENTH_MARGIN = 0.03  # how near a rounding tie (in tenths) a printed value may lie: the client works in float


def vadd(a: Vec, b: Vec, scale: float = 1.0) -> Vec:
    return (a[0] + scale * b[0], a[1] + scale * b[1], a[2] + scale * b[2])


def combine(axes: Axes, v: Vec) -> Vec:
    """the vector v given along axes, in the frame the axes are given in"""
    out: Vec = (0.0, 0.0, 0.0)
    for axis, part in zip(axes, v, strict=True):
        out = vadd(out, axis, part)
    return out


def angle_vectors(angles: Vec) -> Axes:
    """q_shared.c's AngleVectors: forward, right and up of a pitch, yaw and roll in degrees"""
    p, y, r = (math.radians(a) for a in angles)
    sp, cp, sy, cy, sr, cr = math.sin(p), math.cos(p), math.sin(y), math.cos(y), math.sin(r), math.cos(r)
    return (
        (cp * cy, cp * sy, -sp),
        (-sr * sp * cy + cr * sy, -sr * sp * sy - cr * cy, -sr * cp),
        (cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp),
    )


def model_axes(angles: Vec) -> Axes:
    """the axes (forward, left, up) a model with these angles is drawn along: the roll is the other way to a view's"""
    f, right, u = angle_vectors((angles[0], angles[1], -angles[2]))
    return f, (-right[0], -right[1], -right[2]), u


def model_angles(axes: Axes) -> Vec:
    """the model angles of the axes: the pitch from -90 to 90 from the forward axis's fall against its level length"""
    f, left, u = axes
    level = f[0] * f[0] + f[1] * f[1]
    pitch = math.degrees(math.atan2(-f[2], math.sqrt(level)))
    if level < LEVEL_EPSILON:
        return (pitch, math.degrees(math.atan2(-left[0], left[1])), 0.0)
    return (pitch, math.degrees(math.atan2(f[1], f[0])), math.degrees(math.atan2(-left[2], u[2])))


def wrap180(a: float) -> float:
    a = math.fmod(a, FULL_TURN)
    return a - FULL_TURN if a > HALF_TURN else a + FULL_TURN if a <= -HALF_TURN else a


def tenths(v: float) -> float:
    """v as host_parts prints it: in tenths, rounded as the client does. A value this near a tie is refused (the client
    works in float, so it could print the other tenth)"""
    x = v * 10 + 0.5
    if abs(x - round(x)) < TENTH_MARGIN:
        msg = f"{v} lies at a rounding tie of the printed tenths"
        raise ValueError(msg)
    return math.floor(x) / 10


@dataclass(frozen=True)
class Group:
    """one group of a layout (kp_entity_layout_group_t): the parts it holds (a mask), how it turns, its pivot and
    offset, and the frame its model parts and the entity's own model are drawn at (the entity's, or fixed)"""

    parts: int
    turn: int = 0  # 0 as the entity, 1 by the direction
    yaw_factor: float = 1.0
    pitch_factor: float = 1.0
    yaw_clamp: tuple[float, float] = (-180.0, 180.0)
    pitch_clamp: tuple[float, float] = (-90.0, 90.0)
    pivot: Vec = (0.0, 0.0, 0.0)
    offset: Vec = (0.0, 0.0, 0.0)
    fixed_frame: int | None = None

    def words(self) -> list[object]:
        """the words of a partlayout line after the layout's number"""
        rule = 0 if self.fixed_frame is None else 1
        return [self.parts, self.turn, self.yaw_factor, self.pitch_factor, *self.yaw_clamp, *self.pitch_clamp,
                *self.pivot, *self.offset, rule, self.fixed_frame or 0]  # fmt: skip


# the client's own drawing of a custom player's attached model, as a group
OWN_TURN = Group(BIT_ATTACHED, turn=1, pitch_factor=PITCH_SHARE)


@dataclass(frozen=True)
class Pose:
    origin: Vec
    angles: Vec
    turned: bool  # the group turned by a direction


def group_pose(origin: Vec, angles: Vec, direction: tuple[float, float] | None, g: Group) -> Pose:
    """the pose of group g on an entity drawn at origin with angles and the direction (pitch, yaw), or none"""
    e = model_axes(angles)
    turned = g.turn == 1 and direction is not None
    y = p = 0.0
    if turned and direction:
        d = angle_vectors((direction[0], direction[1], 0))[0]
        f, left, u = (sum(a * b for a, b in zip(d, axis, strict=True)) for axis in e)
        level = f * f + left * left
        y = math.degrees(math.atan2(left, f)) if level >= LEVEL_EPSILON else wrap180(direction[1] - angles[1])
        p = -math.degrees(math.atan2(u, math.sqrt(level)))
        y = min(max(g.yaw_factor * y, g.yaw_clamp[0]), g.yaw_clamp[1])
        p = min(max(g.pitch_factor * p, g.pitch_clamp[0]), g.pitch_clamp[1])
    if y == 0 and p == 0:
        return Pose(vadd(origin, combine(e, g.offset)), angles, turned)
    turn = model_axes((p, y, 0.0))
    axes: Axes = (combine(e, turn[0]), combine(e, turn[1]), combine(e, turn[2]))  # G, in the world's frame
    shift = vadd(combine(e, vadd(g.pivot, g.offset)), combine(axes, g.pivot), -1)
    return Pose(vadd(origin, shift), model_angles(axes), turned)


@dataclass(frozen=True)
class Entry:
    """a line of host_parts: a part's number, origin, angles and frame"""

    part: int
    origin: Vec
    angles: Vec
    frame: int

    def where(self) -> str:
        return ",".join(f"{tenths(v):.1f}" for v in self.origin)

    def line(self, number: int, *, origin: bool) -> str:
        where = f" origin {self.where()}" if origin else ""
        angles = ",".join(f"{tenths(wrap180(a)):.1f}" for a in self.angles)
        return f"host_parts {number} part {self.part}{where} angles {angles} frame {self.frame}"


@dataclass(frozen=True)
class Body:
    """an entity as the scene sees it: where it is drawn, what it holds and the layout and direction it has"""

    number: int
    origin: Vec
    angles: Vec
    frame: int = 0
    custom: bool = False  # drawn as a custom player (model 255), with its attached model when bag is set
    bag: bool = False
    parts: tuple[int, ...] = ()  # the parts that hold a server model
    layout: tuple[Group, ...] = ()  # the groups of the entity's layout; none: no layout
    direction: tuple[float, float] | None = None  # pitch, yaw

    def group_of(self, bit: int) -> Group | None:
        return next((g for g in self.layout if g.parts & bit), None)

    def attached(self) -> Entry:
        """the attached model: at its group's origin and angles pitched BAG_PITCH more, at frame 0, its offset along the
        group's angles when the group turned by a direction (else the entity's)"""
        pose = group_pose(self.origin, self.angles, self.direction, self.group_of(BIT_ATTACHED) or OWN_TURN)
        f, right, u = angle_vectors(pose.angles if pose.turned else self.angles)
        v = vadd(vadd((0.0, 0.0, 0.0), f, -18), u, 14)
        origin = vadd(vadd(pose.origin, v), right, -4)
        return Entry(PART_BAG, origin, (pose.angles[0] + BAG_PITCH, pose.angles[1], pose.angles[2]), 0)

    def model(self, part: int, bit: int) -> Entry:
        """a model of the entity: in its group when it has one, else as the client draws it without (a custom player's
        server model at the entity's angles and frame 0, any other model at the entity's pose and frame)"""
        g = self.group_of(bit)
        if g is None:
            return Entry(part, self.origin, self.angles, 0 if self.custom else self.frame)
        pose = group_pose(self.origin, self.angles, self.direction, g)
        return Entry(part, pose.origin, pose.angles, self.frame if g.fixed_frame is None else g.fixed_frame)

    def draw(self) -> list[Entry]:
        """the entity's entries in the scene's order"""
        out = [self.attached()] if self.custom and self.bag else []
        out += [] if self.custom else [self.model(PART_WHOLE, BIT_MODEL)]
        return out + [self.model(part, 1 << part) for part in self.parts]

    def lines(self, *, origin: bool = True) -> list[str]:
        """what host_parts prints for the entity"""
        return [e.line(self.number, origin=origin) for e in self.draw()] + [f"host_parts {self.number} end"]


def spawn_body(s: Scene, b: Body, model: str = BOX) -> None:
    """the lines that make the entity at frame 0 (a custom player has the money bag when it has bag, a server model
    in each of its parts, and the frame and angles); its layout number comes in a line of its own"""
    s.sv(0, "spawn", b.number, model, *b.origin)
    if b.custom:
        s.sv(0, "set", b.number, "model", 255)
    s.sv(0, "set", b.number, "angles", *b.angles)
    if b.frame:
        s.sv(0, "set", b.number, "frame", b.frame)
    if b.bag:
        s.sv(0, "set", b.number, "renderfx2", 256)
    for part in b.parts:
        s.sv(0, "set", b.number, "part", part, TWOBOX, 0)


def layout_lines(s: Scene, layouts: dict[int, tuple[Group, ...]]) -> None:
    """the level's frame-0 lines that look the extension up (so that the level declares the layouts' table and the
    layout field) and define each layout"""
    s.sv(0, "enttable")
    for number, groups in layouts.items():
        for g in groups:
            s.sv(0, "partlayout", number, *g.words())


def sample(s: Scene, frame: int, *bodies: Body, origin: bool = True) -> None:
    """host_parts of each entity at host frame frame, and the lines it must print"""
    for b in bodies:
        s.cl(frame, f"host_parts {b.number}" + (" origin" if origin else ""))
        s.prints += b.lines(origin=origin)


# the layouts of the scenes. 1: a custom player's, three groups (the entity's lower parts and a server model in part 7
# moved 8 ahead and 4 down, and the parts that follow the direction about a point 16 up); 2: a plain model's own model
# as the entity and its part 0 by the direction about a point 8 ahead; 3: a custom player's part 7 alone
OFFSET = (8.0, 0.0, -4.0)
PLAYER_LAYOUT = (
    Group(1 << 2, offset=OFFSET),
    Group(1 << 7, offset=OFFSET, fixed_frame=1),
    # parts 0, 1, 3 and the attached models
    Group(0x20B, turn=1, pitch_factor=0.5, yaw_clamp=(-60.0, 60.0), pivot=(0.0, 0.0, 16.0), offset=OFFSET),
)
PLAIN_LAYOUT = (Group(BIT_MODEL), Group(1 << 0, turn=1, pivot=(8.0, 0.0, 0.0)))
SEVEN_LAYOUT = (Group(1 << 7, offset=OFFSET, fixed_frame=1),)
CUSTOM_PARTS = (0, 2, 7)  # the custom players' parts that hold a server model


@scene
def kpnp_part_layout() -> Scene:
    """An entity's part layout over KPNP (the stub game looks the extension up as the level spawns, so that the level
    declares the layout table and the entity field, sets three layouts and gives three entities their numbers).
    Entity 4 is a custom player (model 255) at (160, 96.125, 0), turned to 45 degrees, at frame 3, with a money bag
    and a server model in parts 0, 2 and 7; its layout holds part 2 (turns as the entity, the entity's frame, offset
    8 ahead and 4 down), part 7 (as the entity, fixed frame 1, the same offset) and parts 0, 1, 3 and the attached
    model (turn by the direction: yaw factor 1 within 60 degrees either way, pitch factor 0.5, pivot 16 up, the same
    offset, the entity's frame). Entity 5 is a plain model at (200, 160, 0) at frame 2 with a server model in part
    0; its layout holds the model (as the entity) and part 0 (turn by the direction, factors 1 and 1, pivot 8
    ahead). Entity 6 is a custom player like entity 4 whose layout holds part 7 alone (as the entity, fixed frame 1,
    offset 8 ahead and 4 down), so that its other parts and its money bag are drawn as the client draws a custom
    player without a layout. The prints are the pose of game/kp_entity.h worked out by Body.draw above. Sampled
    at host frames 70 (no direction: the groups that turn by it do not turn, so the parts of entity 4 sit at the
    entity's angles, 8 ahead and 4 down of the origin, parts 0 and 2 and the model at the entity's frame, 3 and 2,
    part 7 at frame 1 and the money bag at frame 0), 150 (the direction yaw 90, pitch 30 given at frame 12: entity
    4's turn group takes 45 degrees of yaw, 15 of pitch, about the pivot, and its bag follows it; entity 5's part 0
    turns 45 and 30 about the point ahead; entity 6's bag and server models in parts 0 and 2 keep the client's own
    drawing, the bag turned to yaw 90 and a third of the pitch, the server models at the entity's angles and frame
    0, while its part 7 draws as the group), 220 (entity 4 given yaw 150, pitch -20 at frame 18: 105 degrees of
    turn, held at 60, and -10 of pitch) and 300 (entity 4's layout number taken away at frame 26: every model of it
    is drawn as the client's own, the bag turned to yaw 150, pitch -6.7 and 30 more). Then a second level, whose
    lines look nothing up (no direction, no layout): the custom player at (96, 64, 0) has its yaw changed every 2
    frames between 135 and 45 degrees. While the angles lerp, the money bag's origin is the offset along the
    entity's state angles (the client's own offset, as before layouts), at the end of one of the two turns, never
    the offset along the lerped angles it is drawn at (a line with the bag's yaw between 135 and 45 degrees holds
    one of the two origins); the server model in part 7 is at the entity's origin, with no offset and at frame 0,
    and when the angles have settled (45) every line is the client's own drawing. No twin: protocol 32 sends no
    layout."""
    k = KPNP_FIRST
    player = Body(k, (160, 96.125, 0), (0, 45, 0), 3, custom=True, bag=True, parts=CUSTOM_PARTS, layout=PLAYER_LAYOUT)
    plain = Body(k + 1, (200, 160, 0), (0, 45, 0), 2, parts=(0,), layout=PLAIN_LAYOUT)
    seven = Body(k + 2, (120, 160, 0), (0, 45, 0), 3, custom=True, bag=True, parts=CUSTOM_PARTS, layout=SEVEN_LAYOUT)
    s = new_kpnp(kpnp_part_layout, frames=960, twin=False)
    layout_lines(s, {1: PLAYER_LAYOUT, 2: PLAIN_LAYOUT, 3: SEVEN_LAYOUT})
    for b in (player, plain, seven):
        spawn_body(s, b)
    for b, layout in ((player, 1), (plain, 2), (seven, 3)):
        s.sv(0, "elayout", b.number, layout)
        s.sv(12, "dir", b.number, 90, 30)
    s.sv(18, "dir", k, 150, -20)
    s.sv(26, "elayout", k, 0)
    s.state.append(" partlayout=1")  # the client-state log holds the number the client was sent
    bodies = (player, plain, seven)
    sample(s, 70, *bodies)
    turned = [replace(b, direction=(30, 90)) for b in bodies]
    sample(s, 150, *turned)
    sample(s, 220, replace(player, direction=(-20, 150)))
    sample(s, 300, replace(player, direction=(-20, 150), layout=()))
    # the second level: the money bag mid-lerp, then settled
    s.sv(36, "changemap", MAP)
    bag = Body(k, (96, 64, 0), (0, 45, 0), custom=True, bag=True, parts=(7,))
    s.sv(0, "spawn", k, BOX, *bag.origin)
    s.sv(0, "set", k, "model", 255)
    s.sv(0, "set", k, "angles", *bag.angles)
    s.sv(0, "set", k, "renderfx2", 256)
    s.sv(0, "set", k, "part", 7, TWOBOX, 0)
    for i, frame in enumerate(range(14, 41, 2)):
        s.sv(frame, "set", k, "angles", 0, 135 if i % 2 == 0 else 45, 0)
    origins = "|".join(re.escape(replace(bag, angles=(0, yaw, 0)).attached().where()) for yaw in (135, 45))
    for frame in range(590, 711, 7):
        s.cl(frame, f"host_parts {k} origin")
    s.log.append(rf"host_parts {k} part -3 origin (?:{origins}) angles 30\.0,(?!135\.0,|45\.0,)\S+,0\.0 frame 0")
    s.cl(900, f"host_parts {k} origin")
    s.prints += replace(bag).lines()
    s.never += [f"host_parts {k} part 7 origin 101.7,69.7,-4.0", f"host_parts {k} part 7 origin 90.3,69.7,-4.0"]
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_part_layout_tilt() -> Scene:
    """What a turn by the direction is on a tilted entity: the direction is taken along the entity's own axes (its
    local turn), so the group's forward axis lies along the direction whatever the entity's tilt, and the group's
    roll is what that turn leaves. Entity 4 is a plain model pitched 20, turned to 55 and rolled 30, with a server
    model in part 0, whose layout holds part 0 alone (turn by the direction, factors 1 and 1, open clamps, no pivot
    or offset); entity 5 is a custom player tilted the same way, with a money bag and a server model in part 7, that
    has a direction and no layout, so that the client draws it as it does without one. Before the direction (host
    frame 70) every model is at the entity's angles (20, 55, 30), the bag pitched 30 more (50, 55, 30). With the
    direction yaw 90, pitch 30 (given at frame 12), sampled at 150: part 0 of entity 4 is drawn with pitch 30 and
    yaw 90, the direction's own, and the roll its local turn leaves, and its own model, which no group holds, stays
    at the entity's angles; entity 5's server model stays at the entity's angles at frame 0, and its bag follows the
    client's own turn (yaw factor 1, pitch factor a third, in the entity's frame), pitched 30 more. The prints are
    worked out by Body.draw above (no origins: the angles are the pin). No twin: protocol 32 sends no layout."""
    k = KPNP_FIRST
    tilt = (20.0, 55.0, 30.0)
    plain = Body(k, (160, 96, 0), tilt, parts=(0,), layout=(Group(1 << 0, turn=1),))
    custom = Body(k + 1, (200, 160, 0), tilt, custom=True, bag=True, parts=(7,))
    s = new_kpnp(kpnp_part_layout_tilt, twin=False)
    layout_lines(s, {1: plain.layout})
    spawn_body(s, plain)
    spawn_body(s, custom)
    s.sv(0, "elayout", plain.number, 1)
    sample(s, 70, plain, custom, origin=False)
    s.sv(12, "dir", plain.number, 90, 30)
    s.sv(12, "dir", custom.number, 90, 30)
    sample(s, 150, replace(plain, direction=(30, 90)), replace(custom, direction=(30, 90)), origin=False)
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_part_layout_own() -> Scene:
    """The client's own entity drawn by a layout, in the chase camera of the example movement module's second type,
    with server models in parts 0 and 7 of the player's entity. Its layout is layout 1 of kpnp_part_layout (part 2: as
    the entity; part 7: as the entity, fixed frame 1; parts 0, 1, 3 and the attached model: turn by the direction about
    a point 16 up, yaw factor 1 within 60 degrees, pitch factor 0.5, offset 8 ahead and 4 down). The game gives the
    entity the direction yaw 90, which the client does not take for its own entity: its own direction is its predicted
    view, level and straight ahead. So at rest on the floor (host frame 135) the entity is level at yaw 0 at the
    placement's (64, 128), and part 0 and part 7 are 8 ahead of it at angles 0, 0, 0, part 7 at frame 1 and part 0 at
    the entity's (0); with the game's direction part 0 would be turned 60 degrees. The prediction misses nothing. The
    test game cannot give the player's entity a money bag, so the group's attached model is not listed; part 0 stands
    for the group. No twin: protocol 32 sends no layout."""
    s = new_kpnp(kpnp_part_layout_own, frames=200, twin=False)
    s.map = MAP_RAMP
    with_vehicle(s)
    layout_lines(s, {1: PLAYER_LAYOUT})
    in_vehicle(s, PM_BIKE, VEHICLE_START)
    s.sv(ENTER, "ps", "pm_flags", PMF_CHASECAM)
    s.sv(ENTER, "ps", "entpart", 0, TWOBOX, 0)
    s.sv(ENTER, "ps", "entpart", 7, TWOBOX, 0)
    s.sv(ENTER, "elayout", 1, 1)
    s.sv(ENTER, "dir", 1, 90, 0)
    s.cl(130, "set cl_showmiss 1")
    s.cl(135, "host_parts 1 origin")
    rest = r"origin 72\.0,128\.0,\S+ angles 0\.0,0\.0,0\.0"
    s.log += [
        rf"host_parts 1 part 0 {rest} frame 0",
        rf"host_parts 1 part 7 {rest} frame 1",
    ]
    s.never.append("prediction miss")
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_part_layout_hostile() -> Scene:
    """A server whose layout texts no client may take (host_kpnp_layout, a setting of the host read when the server
    sets the table's entries, as host_kpnp_dirreal is read when classes are declared) and a table too wide for the
    client. On the first level layouts 1 to 8 hold the same group (part 7: as the entity, fixed frame N for layout
    N, offset 8 ahead and 4 down), and the host sends each as a text that is not a layout: in turn an upper case
    text, a text of 127 bytes, a factor that is not a number, two groups that hold one part, turn 2, frame rule 2, a
    factor of 17 and a minimum above its maximum; layout 9 is the same group sent as it is. Entities 4 to 12 are
    custom players (model 255) at (70 + 16 i, 40, 0) for i from 0, turned to 45 degrees, with a money bag and a
    server model in part 7, entity 4 + i having layout 1 + i and the direction yaw 90, pitch 30 (given at frame 12).
    The client takes none of the eight texts: each of entities 4 to 11 is drawn as the client draws a custom player
    without a layout (part 7 at the entity's origin, angles and frame 0, the bag turned to yaw 90 and a third of the
    pitch, pitched 30 more), where an accepted layout would put part 7 8 ahead and 4 down at frame 1 + i. Entity 12,
    whose layout is sent as it is, is drawn by it (part 7 offset, at frame 9; its bag is the client's own, as no
    group holds it), so that the table is bound and it is each text that is refused. On the second level the server
    declares KP_part_layouts with 300 entries (host_kpnp_widen, as kpnp_table_bound widens a table), more than the
    client holds layouts for: the client leaves the table unbound, with a line, and entity 4, now at (100, 120, 0)
    with layout 9 (the same layout, set again) and the same direction, is drawn as the client's own, with part 7 at
    frame 0 and no offset. The connection stays: the lines of host_parts arrive after the table and the client is in
    the game at the end. No twin: protocol 32 sends no layout."""
    k = KPNP_FIRST

    def level(number: int) -> tuple[Body, ...]:
        """the custom players of the level as the client draws them: entity 4 + i has layout 1 + i, and the one whose
        layout is number is drawn by it"""
        return tuple(
            Body(k + i, (70 + 16 * i, 40, 0), (0, 45, 0), custom=True, bag=True, parts=(7,), direction=(30, 90),
                 layout=(Group(1 << 7, offset=OFFSET, fixed_frame=i + 1),) if i + 1 == number else ())
            for i in range(9)
        )  # fmt: skip

    layouts: dict[int, tuple[Group, ...]] = {n: (Group(1 << 7, offset=OFFSET, fixed_frame=n),) for n in range(1, 10)}
    s = new_kpnp(kpnp_part_layout_hostile, frames=560, twin=False)
    s.settings = ("host_kpnp_layout 1",)
    layout_lines(s, layouts)
    for b in level(0):
        spawn_body(s, b)
        s.sv(0, "elayout", b.number, b.number - k + 1)
        s.sv(12, "dir", b.number, 90, 30)
    sample(s, 150, *level(9)[:8])
    sample(s, 160, level(9)[8])  # (host_parts lists up to eight entities a scene)
    s.cl(5, 'set host_kpnp_widen "KP_part_layouts 300"')
    s.sv(20, "changemap", MAP)
    layout_lines(s, {9: layouts[9]})  # (the second level's lines)
    first = replace(level(9)[0], origin=(100, 120, 0))
    spawn_body(s, first)
    s.sv(0, "elayout", first.number, 9)
    s.sv(12, "dir", first.number, 90, 30)
    own = replace(first, layout=())
    sample(s, 440, own)
    sample(s, 500, own)
    s.prints.append("KPNP: KP_part_layouts of 300 entries is not used: this client holds 256")
    s.log_never += CLOSED_NORMAL
    return s


# ---- an entity's lights over KPNP ----
# The stub game looks the extension up as the level spawns (sv 0 enttable), defines light numbers with its lightdef
# lines (frame-0 lines: LightDefine is allowed only while the map spawns) and gives entities a number with lightset.
# The null renderer records each scene's lights in the replay record, so the scene's hash covers where each light is
# placed. No twin: protocol 32 sends no lights.

# number 1: a point light, a spot with a cookie aimed along the entity's direction, and a point light whose offset
# passes the wall of room A 160 units to the entity's left, so that it stops short of the wall
LIGHT_ONE = (
    "{ kind point color '1 0.5 0.25' range 200 offset '0 0 32' } "
    "{ kind spot range 300 cone 40 aim direction cookie pics/gen_lens.tga } "
    "{ kind point range 100 offset '0 200 0' }"
)
# number 2: a spot with a flare that converges on where the entity's direction meets the map, and a cookie that is
# missing
LIGHT_TWO = (
    "{ kind spot color '0.5 0.5 1' range 250 cone 30 offset '16 0 24' angles '30 0 0' flare 1 aim converge "
    "cookie pics/gen_missing.tga }"
)
# number 3, for the client's own entity: a spot in the view's frame that converges on where the view looks
LIGHT_VIEW = "{ kind spot view_offset '8 -6 -4' aim converge }"


def light_level(s: Scene, k: int) -> None:
    """the frame-0 lines of a level that defines light numbers 1, 2 and 3 (LIGHT_ONE, LIGHT_TWO, LIGHT_VIEW) and
    spawns entity k carrying 1 and k + 1 carrying 2, each with a direction; the cookie is in the home folder"""
    s.home_files["pics/gen_lens.tga"] = content.texture((255, 255, 255), (64, 64, 64), 16, 16, cell=4)
    s.sv(0, "enttable")
    s.sv(0, "lightdef", 1, LIGHT_ONE)
    s.sv(0, "lightdef", 2, LIGHT_TWO)
    s.sv(0, "lightdef", 3, LIGHT_VIEW)
    s.sv(0, "spawn", k, BOX, 160, 96, 0)
    s.sv(0, "spawn", k + 1, BALL, 200, 160, 0)
    s.sv(0, "lightset", k, 1)
    s.sv(0, "lightset", k + 1, 2)
    s.sv(12, "dir", k, 0, 20)
    s.sv(12, "dir", k + 1, 90, 30)


@scene
def kpnp_entity_light() -> Scene:
    """An entity's lights over KPNP: the level defines light numbers 1 (a point light 32 above the entity, a spot with a
    cookie aimed along its direction, and a point light 200 to its left, past the wall, which stops short of it), 2 (a
    spot 16 ahead and 24 up with a flare, converging on where the entity's direction meets the map, whose cookie is
    missing) and 3 (a spot in the view's frame converging on where the view looks). Entity 4, given the direction yaw 0,
    pitch 20, carries 1 and entity 5, given yaw 90, pitch 30, carries 2; the client's own entity carries 3. Entity 4
    then changes to number 2 and back to 1, entity 5 to none, and a third entity spawned with number 1 is removed. Each
    scene's lights are in the replay record. No twin: protocol 32 sends no lights."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_entity_light, frames=500, twin=False)
    light_level(s, k)
    s.sv(ENTER + 2, "lightset", 1, 3)
    s.sv(ENTER + 10, "lightset", k, 2)
    s.sv(ENTER + 20, "lightset", k, 1)
    s.sv(ENTER + 24, "lightset", k + 1, 0)
    s.sv(ENTER + 26, "spawn", k + 2, CUBE, 180, 200, 8)
    s.sv(ENTER + 26, "lightset", k + 2, 1)
    s.sv(ENTER + 32, "remove", k + 2)
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_entity_light_wide() -> Scene:
    """A lights table wider than the client holds: the first level is kpnp_entity_light's first (numbers 1 and 2 on
    entities 4 and 5); on the second the server declares KP_lights with 300 entries (host_kpnp_widen, as
    kpnp_part_layout_hostile widens its table), more than the client's 256. The client leaves the table unbound, with
    a line, and draws no lights of the entities on that level; the connection stays and the client is in the game at
    the end. No twin: protocol 32 sends no lights."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_entity_light_wide, frames=400, twin=False)
    light_level(s, k)
    s.cl(5, 'set host_kpnp_widen "KP_lights 300"')
    s.sv(20, "changemap", MAP)
    light_level(s, k)  # (the second level's lines)
    s.prints.append("KPNP: KP_lights of 300 entries is not used: this client holds 256")
    s.log_never += CLOSED_NORMAL
    return s


@scene
def kpnp_entity_light_refused() -> Scene:
    """A light number's entry the client refuses: the first level is kpnp_entity_light's first; on the second the
    server sends light number 2's entry with its first letter in upper case (host_kpnp_light), which no client takes.
    Entity 4 keeps number 1's lights and entity 5, on number 2, has none; then entity 4 changes to number 2 and loses
    its lights, so the refused entry left the number with none rather than its old lights. The connection stays and
    the client is in the game at the end. No twin: protocol 32 sends no lights."""
    k = KPNP_FIRST
    s = new_kpnp(kpnp_entity_light_refused, frames=400, twin=False)
    light_level(s, k)
    s.cl(5, "set host_kpnp_light 1")
    s.sv(20, "changemap", MAP)
    light_level(s, k)  # (the second level's lines)
    s.sv(ENTER + 10, "lightset", k, 2)
    s.log_never += CLOSED_NORMAL
    return s


# ---- a map's lights ----

MAP_LIGHTS = "gen_lights"
# the kp_light entities added to the generated rooms: a point light and a styled spot in room A, a spot aimed at a
# target in room B, and one whose range the rule refuses
MAP_LIGHT_ENTITIES = (
    '{ "classname" "kp_light" "origin" "96 128 96" "color" "1 0.8 0.6" "range" "256" "_tb_layer" "1" }\n'
    '{ "classname" "kp_light" "kind" "spot" "origin" "160 64 120" "style" "1" "cone" "50" "angle" "-2" }\n'
    '{ "classname" "kp_light" "kind" "spot" "origin" "384 128 120" "target" "gen_spot" "beam" "0.25" }\n'
    '{ "classname" "info_null" "targetname" "gen_spot" "origin" "448 96 0" }\n'
    '{ "classname" "kp_light" "origin" "64 64 64" "range" "0" }\n'
)


def lights_map() -> bytes:
    """the generated rooms with MAP_LIGHT_ENTITIES in their entities"""
    return bsp.two_rooms(**content.ROOMS["gen_rooms"], entities=MAP_LIGHT_ENTITIES)


@scene
def map_lights() -> Scene:
    """A map's own lights: the generated rooms with kp_light entities (a point light, a spot pointing down whose light
    style pulses, a spot aimed at an info_null in the other room, and one whose range is 0). The client reads the
    three the rule takes as the map loads and adds them to each scene (the map's two clusters see each other, so none is
    culled); the null renderer records them in the replay record. It says which entity it does not use, and why."""
    s = new(map_lights)
    s.map = MAP_LIGHTS
    s.home_files[f"maps/{MAP_LIGHTS}.bsp"] = lights_map()
    s.sv(0, "cs", "light", 1, "mmnnoopqrstuvwxyzyxwvutsrqponnm")
    s.prints.append("Map entity 6 is not used as a kp_light: range")  # (blocks 0 and 1: the world and the door)
    return s


# ---- a game's HUD elements (game/kp_hud.h) ----
# The stub game looks the extension up on a level's hudtable line (frame 0), and each hud verb prints its words, a text
# as its length, then the status the call answered (tests/README.md, the stub game's verbs). hud() writes a verb's line
# with the print it must make exactly once, so that every print belongs to one call: a scene in which two calls would
# print the same line is refused as it is written. The KPNP scenes have no twin: a protocol 32 client draws no
# elements, which hud_p32 shows.

HUD_OK, HUD_NOT_SHOWN, HUD_BAD_CLIENT, HUD_BAD_VALUE, HUD_NO_ELEMENT, HUD_NO_ROOM = range(6)
HUD_TEXT, HUD_TABLE, HUD_LAYOUT = 1, 2, 3
HUD_TOP_LEFT, HUD_TOP_RIGHT, HUD_BOTTOM_LEFT = 0, 2, 6
HUD_ALIGN_LEFT, HUD_ALIGN_CENTRE, HUD_ALIGN_RIGHT = 0, 1, 2
HUD_HIDE_LAYOUT = 0x02
HUD_SOURCE_NUMBER = 0
HUD_TEXT_MAX = 1023  # the bytes of a slot's text
HUD_ELEMENTS, HUD_TEXT_ROOM = 256, 256 * 1024  # the room the engine's client offers (qcommon/hudset.h)
STAT_HIDE_HUD = 30
PLAYER = 0  # the player's client number
WHITE, GREEN, YELLOW = 0xFFFFFFFF, 0x40FF40FF, 0xFFE040FF


def hud(s: Scene, frame: int, verb: str, *words: object, status: int | None) -> None:
    """the stub game's hud verb at frame, and the line it must print exactly once: the words, a hudtext's text as its
    length, then status (None: the level has no table, and the line ends with -)"""
    s.sv(frame, verb, *words)
    shown = [str(w) for w in words]
    if verb == "hudtext":
        shown[3] = str(len(shown[3]))  # the text, as its length
    line = " ".join([verb, *shown, "-" if status is None else str(status)])
    if line in s.once:
        msg = f"two calls of the scene would print the same line: {line}"
        raise ValueError(msg)
    s.once.append(line)


def element(
    kind: int,
    anchor: int,
    box: tuple[int, int, int, int],
    *,
    colour: int = WHITE,
    align: int = HUD_ALIGN_LEFT,
    flags: int = 0,
    columns: tuple[tuple[int, int], ...] = (),
) -> tuple[object, ...]:
    """the words of hudset after the client number and the id: an element placed by its box (x, y, width, height) at
    depth 0, in the font's own size, with no picture, and a table's columns as (stop, alignment)"""
    return (kind, anchor, *box, 0, f"0x{colour:08x}", align, 16, flags, 0, *(f"{c}:{a}" for c, a in columns))


def colour_number(colour: int) -> int:
    """a colour 0xRRGGBBAA as Value's signed number"""
    return colour - (1 << 32) if colour >= 1 << 31 else colour


def new_hud(f: Callable[[], Scene], frames: int) -> Scene:
    """a KPNP scene whose level looks the HUD extension up. The client must stay on its one connection to the end: it
    closes the connection for a record it cannot hold."""
    s = new_kpnp(f, frames, twin=False)
    s.sv(0, "hudtable")
    s.log_never += [*CLOSED_NORMAL, r"hud_unsent=[1-9]"]
    s.log_count[CLIENT_CLOSED] = 1
    return s


@scene
def kpnp_hud_text() -> Scene:
    """A game's HUD elements over KPNP (hudtable): hudshown answers OK; a TEXT element at the top right, its lines
    right-aligned, with three lines set as the player enters, the second changed later, the first emptied and the
    third given a colour; it is drawn in every frame while no layout or inventory shows, and over the scoreboard's
    layout while that shows. A second element with HIDE_LAYOUT is hidden while the layout shows. Both are removed at
    the end, and a second removal answers NO_ELEMENT. The client-state log's hud lines follow each change."""
    e = ENTER
    s = new_hud(kpnp_hud_text, frames=400)
    hud(s, e, "hudshown", PLAYER, HUD_TEXT, status=HUD_OK)
    panel = element(HUD_TEXT, HUD_TOP_RIGHT, (-8, 8, 240, 54), align=HUD_ALIGN_RIGHT)
    hud(s, e, "hudset", PLAYER, 1, *panel, status=HUD_OK)
    for n, line in enumerate(("first line", "second line", "third line")):
        hud(s, e, "hudtext", PLAYER, 1, n, line, status=HUD_OK)
    hidden = element(HUD_TEXT, HUD_BOTTOM_LEFT, (8, -48, 320, 18), flags=HUD_HIDE_LAYOUT)
    hud(s, e, "hudset", PLAYER, 2, *hidden, status=HUD_OK)
    hud(s, e, "hudtext", PLAYER, 2, 0, "hidden while the scoreboard shows", status=HUD_OK)
    hud(s, e + 3, "hudtext", PLAYER, 1, 1, "the second line, changed", status=HUD_OK)
    hud(s, e + 5, "hudtext", PLAYER, 1, 0, "", status=HUD_OK)
    hud(s, e + 7, "hudvalue", PLAYER, 1, 2, HUD_SOURCE_NUMBER, colour_number(GREEN), status=HUD_OK)
    s.sv(e + 9, "layout", "xv 32 yv 16 string scoreboard xv 32 yv 32 string second_row")
    s.sv(e + 9, "ps", "stat", STAT_LAYOUTS, 1)
    s.sv(e + 14, "ps", "stat", STAT_LAYOUTS, 0)
    hud(s, e + 17, "hudremove", PLAYER, 1, status=HUD_OK)
    hud(s, e + 17, "hudremove", PLAYER, 2, status=HUD_OK)
    hud(s, e + 18, "hudremove", PLAYER, 1, status=HUD_NO_ELEMENT)
    return s


def standings_row(position: int, name: str, laps: int, tenths: int) -> str:
    """a row of the standings: position, name, laps and time, separated by tabs"""
    return f"{position}\t{name}\t{laps}/5\t{tenths // 600}:{tenths // 10 % 60:02d}.{tenths % 10}"


@scene
def kpnp_hud_table() -> Scene:
    """A TABLE element over KPNP as a race's standings: eight rows of position, name, laps and time at four column
    stops, the time right-aligned at its stop and the laps centred, the viewer's row (unnamed) coloured. Its rows
    change one at a time: Kiera passes Bram, then the viewer passes Fabian and the colour moves with the viewer's row.
    Each cell is drawn at its column's stop. At the end hudclear removes the table (the log's hudgone 1)."""
    e = ENTER
    s = new_hud(kpnp_hud_table, frames=400)
    columns = ((0, HUD_ALIGN_LEFT), (24, HUD_ALIGN_LEFT), (190, HUD_ALIGN_CENTRE), (296, HUD_ALIGN_RIGHT))
    hud(s, e, "hudset", PLAYER, 1, *element(HUD_TABLE, HUD_TOP_LEFT, (8, 40, 300, 144), columns=columns), status=HUD_OK)
    # of different lengths, so a changed row's line differs from the one before (a text prints as its length)
    names = ["Jo", "Ana", "Bram", "Kiera", "Fabian", "unnamed", "Augustin", "Maximilia"]
    for row, name in enumerate(names):
        hud(s, e, "hudtext", PLAYER, 1, row, standings_row(row + 1, name, 3, 623 + 17 * row), status=HUD_OK)
    hud(s, e, "hudvalue", PLAYER, 1, 5, HUD_SOURCE_NUMBER, colour_number(YELLOW), status=HUD_OK)
    for frame, row, name in ((e + 3, 2, "Kiera"), (e + 4, 3, "Bram"), (e + 7, 4, "unnamed"), (e + 8, 5, "Fabian")):
        hud(s, frame, "hudtext", PLAYER, 1, row, standings_row(row + 1, name, 4, 1220 + 9 * row), status=HUD_OK)
    hud(s, e + 8, "hudvalue", PLAYER, 1, 4, HUD_SOURCE_NUMBER, colour_number(YELLOW), status=HUD_OK)
    hud(s, e + 8, "hudvalue", PLAYER, 1, 5, HUD_SOURCE_NUMBER, 0, status=HUD_OK)
    hud(s, e + 12, "hudclear", PLAYER, status=HUD_OK)
    return s


@scene
def kpnp_hud_layout() -> Scene:
    """A LAYOUT element of three slots over KPNP, each run as a program of its own: the first draws, its tokens
    separated by new lines and its cstring holding a line break (both kept); the second has an open quote, which takes
    the rest of its program, so nothing after it is drawn while the third still draws; the third starts with client 0
    0 0 300 0 0 0, whose index is out of range: the command is skipped, the rest of that program draws and the client
    stays in the game. STAT_HIDE_HUD hides the layer, as it hides the status bar, for some frames."""
    e = ENTER
    s = new_hud(kpnp_hud_layout, frames=400)
    hud(s, e, "hudset", PLAYER, 1, *element(HUD_LAYOUT, HUD_TOP_LEFT, (0, 0, 0, 0)), status=HUD_OK)
    programs = (
        'xv\n8\nyv\n120\nstring\nfirst_program\nxv\n8\nyv\n132\ncstring\n"a line\nbroken"',
        'xv 8 yv 160 string before_the_quote "xv 8 yv 172 string swallowed',
        "client 0 0 0 300 0 0 0 xv 8 yv 184 string after_the_skip",
    )
    for n, program in enumerate(programs):
        hud(s, e, "hudtext", PLAYER, 1, n, program, status=HUD_OK)
    s.sv(e + 5, "ps", "stat", STAT_HIDE_HUD, 1)
    s.sv(e + 9, "ps", "stat", STAT_HIDE_HUD, 0)
    s.never.append("ERROR:")
    return s


@scene
def kpnp_hud_level() -> Scene:
    """A game's HUD elements across a level change over KPNP: a panel is set, then the game fills 20 elements of 1,000
    bytes (22,560 bytes of records) one frame before the map changes. The server sends at half the client's rate of
    40,000 bytes a second (2,000 bytes a frame at 10 frames a second) and at most 2,048 bytes at once, so most of the
    fill is unsent at the change. On the new level the client's set is empty until the game sets the panel again, and
    the server's copy is empty too: a text for the old panel answers NO_ELEMENT, and nothing of the old level's arrives
    on the new one. The records left unsent at the change are dropped with the old set, not counted as unsent."""
    e = ENTER
    s = new_hud(kpnp_hud_level, frames=600)
    hud(s, e, "hudshown", PLAYER, HUD_TEXT, status=HUD_OK)
    hud(s, e, "hudset", PLAYER, 100, *element(HUD_TEXT, HUD_TOP_RIGHT, (-8, 8, 200, 18)), status=HUD_OK)
    hud(s, e, "hudtext", PLAYER, 100, 0, "the first level", status=HUD_OK)
    hud(s, e + 2, "hudfill", PLAYER, 20, 1000, status=HUD_OK)
    s.sv(e + 3, "changemap", "gen_rooms2")
    s.sv(0, "hudtable")  # (the second level's lines)
    hud(s, e + 5, "hudtext", PLAYER, 100, 0, "a stale panel", status=HUD_NO_ELEMENT)
    hud(s, e + 5, "hudset", PLAYER, 100, *element(HUD_TEXT, HUD_TOP_RIGHT, (-8, 24, 200, 18)), status=HUD_OK)
    hud(s, e + 5, "hudtext", PLAYER, 100, 0, "the second level", status=HUD_OK)
    s.log_count[r"ev=kpnp\.level conn=\S+ server="] = 2  # the two levels, on one connection
    # the server's close line: the records the library took (about 30 of the 44 set), none counted unsent
    s.log.append(r"ev=kpnp\.closed conn=\S+ client=.* hud_records=\d\d hud_unsent=0 ")
    return s


@scene
def kpnp_hud_room() -> Scene:
    """The client's room over KPNP: the game fills the 256 elements the client holds, each with 1,023 bytes of text,
    and the 257th answers NO_ROOM; a text that fills the client's 262,144 bytes to the last is OK and one byte more
    answers NO_ROOM. Two elements are removed: in the same frame another still answers NO_ROOM (the client holds them
    until their removal is sent), and on the next frame the 257th is OK."""
    e = ENTER
    s = new_hud(kpnp_hud_room, frames=400)
    extra = element(HUD_TEXT, HUD_TOP_LEFT, (8, 8, 0, 0))
    left = HUD_TEXT_ROOM - HUD_ELEMENTS * HUD_TEXT_MAX  # the text room the fill leaves: 256 bytes
    hud(s, e, "hudshown", PLAYER, HUD_TEXT, status=HUD_OK)
    hud(s, e, "hudfill", PLAYER, HUD_ELEMENTS, HUD_TEXT_MAX, status=HUD_OK)
    hud(s, e + 1, "hudset", PLAYER, HUD_ELEMENTS, *extra, status=HUD_NO_ROOM)
    hud(s, e + 1, "hudtext", PLAYER, 7, 1, "x" * left, status=HUD_OK)
    hud(s, e + 2, "hudtext", PLAYER, 7, 1, "y" * (left + 1), status=HUD_NO_ROOM)
    hud(s, e + 3, "hudremove", PLAYER, 0, status=HUD_OK)
    hud(s, e + 3, "hudremove", PLAYER, 1, status=HUD_OK)
    hud(s, e + 3, "hudset", PLAYER, HUD_ELEMENTS + 1, *extra, status=HUD_NO_ROOM)
    hud(s, e + 4, "hudset", PLAYER, HUD_ELEMENTS, *extra, status=HUD_OK)
    return s


@scene
def kpnp_hud_scale() -> Scene:
    """The HUD layer's size and the player's switch over KPNP, at 1920x1080: a TEXT element at the top right is drawn
    at the status bar's scale, 1080 / 840 at hudsize 5 (the default), and at scale 1 after hudsize 0; hudsize 5 draws it
    larger again, then scr_hud 0 hides it with the status bar and 2 draws both again."""
    e = ENTER
    s = new_hud(kpnp_hud_scale, frames=400)
    s.start_settings = ("null_width 1920", "null_height 1080", "hudsize 5")
    panel = element(HUD_TEXT, HUD_TOP_RIGHT, (-8, 8, 200, 18), align=HUD_ALIGN_RIGHT)
    hud(s, e, "hudset", PLAYER, 1, *panel, status=HUD_OK)
    hud(s, e, "hudtext", PLAYER, 1, 0, "the layer", status=HUD_OK)
    s.cl(170, "set hudsize 0")
    s.cl(200, "set hudsize 5")
    s.cl(230, "set scr_hud 0")
    s.cl(260, "set scr_hud 2")
    return s


@scene
def hud_p32() -> Scene:
    """A game's HUD elements over protocol 32 (hudtable): hudshown, hudset, hudtext and hudclear answer NOT_SHOWN,
    nothing is drawn, and the client-state log has no hud line."""
    s = new(hud_p32)
    s.sv(0, "hudtable")
    hud(s, ENTER, "hudshown", PLAYER, HUD_TEXT, status=HUD_NOT_SHOWN)
    hud(s, ENTER, "hudset", PLAYER, 1, *element(HUD_TEXT, HUD_TOP_RIGHT, (-8, 8, 200, 18)), status=HUD_NOT_SHOWN)
    hud(s, ENTER, "hudtext", PLAYER, 1, 0, "never drawn", status=HUD_NOT_SHOWN)
    hud(s, ENTER, "hudclear", PLAYER, status=HUD_NOT_SHOWN)
    return s


# ---- a game's stat bindings (game/kp_hud.h, Bind) ----
# A binding makes a status-bar stat follow the player's predicted movement. The stub game binds with hudbind (its line
# prints the words and the status, as the other hud verbs do); the status bar reads the stat with `pic` or `num`.

HUD_BIND_SOURCE_RECORD_FLOAT, HUD_BIND_SOURCE_RECORD_INT, HUD_BIND_SOURCE_SPEED = 1, 2, 3  # a binding's sources
HUD_BIND_KIND_NUMBER, HUD_BIND_KIND_PICTURE = 1, 2  # and its kinds
STAT_BOUND = 15  # the stat the scenes bind: the engine never reads it
# the example bike's grip meter: its record's float word 12 (the lean in radians, a stand-in for a game's own word) as
# 64 pictures over 0 to 1 (factor 64), the limit's picture from a lean of 0.1 (limit 6.4) and a hold of 0.01 (0.64);
# its 65 pictures are images 2 to 66 (image 1 is the game's icon): levels 0 to 63, then the limit's
METER_WORD, METER_LEVELS, METER_BASE = 12, 64, 2
METER_FACTOR, METER_LIMIT, METER_HOLD = 64, 6.4, 0.64
METER_PICTURES = METER_LEVELS + 1  # the pictures of the levels and the limit's
SERVER_PICTURE = 1  # the server's stat 15: the game's icon, which no level of the meter shows
CL_PREDICT_OFF = 270  # the host frame at which cl_predict is turned off
SPEED_VALUES = 10  # the least number of different speeds the walk shows, on its way up to the walking speed and down


def bind(s: Scene, frame: int, binding: int, *fields: object, status: int | None) -> None:
    """the stub game's hudbind of binding with the fields stat, mode, source, index, kind, factor, base, levels, limit
    and hold, at frame"""
    hud(s, frame, "hudbind", binding, *fields, status=status)


def with_meter(s: Scene) -> None:
    """the example bike's meter: the pictures registered as the level spawns, the game looking the HUD extension up and
    binding stat 15 to the bike's record word 12 as a picture, then at server frame ENTER the status bar that shows
    stat 15 and the server's own stat 15"""
    for k in range(METER_PICTURES):
        s.sv(0, "image", f"/pics/gen/many/p{k:03d}.tga")
    s.sv(0, "hudtable")
    bind(
        s, 0, 0, STAT_BOUND, PM_BIKE, HUD_BIND_SOURCE_RECORD_FLOAT, METER_WORD, HUD_BIND_KIND_PICTURE, METER_FACTOR,
        METER_BASE, METER_LEVELS, METER_LIMIT, METER_HOLD, status=HUD_OK,
    )  # fmt: skip
    s.sv(ENTER, "cs", "statusbar", 0, f"xl 8 yt 40 pic {STAT_BOUND}")
    s.sv(ENTER, "ps", "stat", STAT_BOUND, SERVER_PICTURE)
    s.never.append("KP_hud_binding")  # the client's and the server's lines for a binding that is not used
    s.twin = False  # protocol 32 has no bindings


def meter_drive(f: Callable[[], Scene]) -> Scene:
    """the bike's drive of kpnp_vehicle_bike with the meter: the layout's stat 15 takes the predicted picture on every
    frame of the play"""
    s = vehicle_drive(f, PM_BIKE)
    with_meter(s)
    s.hudstat_runs, s.hudstat_end, s.hudstat_levels, s.hudstat_stat = 1, True, 7, STAT_BOUND
    top = METER_BASE + METER_LEVELS  # the limit's picture
    s.state += [f" hudstat={STAT_BOUND},{METER_BASE},0", f" hudstat={STAT_BOUND},{top},{METER_LEVELS}"]
    return s


@scene
def kpnp_vehicle_stat() -> Scene:
    """The example bike's grip meter, a status-bar stat bound to its record (Bind): the status bar shows stat 15 as a
    picture (`pic 15`) and the server's stat 15 is the game's icon, but the layout takes the picture the client works
    out from the bike's lean (record word 12) after every predicted step: level 0 (the first of the 65 pictures the stub
    game registered, image 2) while the bike stands, up through the levels as it leans into the turn to the right (a
    lean to the left is below 0: level 0), the limit picture (level 64) from a lean of 0.1, and down again within the
    hold as it straightens. Each client-state tick line from the first predicted frame to the last holds
    hudstat=15,<value>,<level> with value = 2 + level, in one run, at seven levels or more (in this drive 0 to 5 and the
    limit picture: one step of the lean passes level 6); the prediction misses nothing and the console has no line about
    a binding that is not used. The 2D hash of each tick pins the picture drawn, the hash of the refdef the view: a
    different server stat 15 changes none of them (the server's stat is not what the layout reads). The twin is not
    played (protocol 32 has no bindings)."""
    return meter_drive(kpnp_vehicle_stat)


@scene
def kpnp_vehicle_stat_unpredicted() -> Scene:
    """The same binding where the prediction is off: the bike drives as in kpnp_vehicle_stat, and the layout's stat 15
    is the server's, the game's icon, wherever the player is not predicted: the game sets PMF_NO_PREDICTION (a chase
    view of another player) from server frame 21 until 24, and from host frame 270 the client sets cl_predict 0. The
    ticks hold hudstat= in two runs (the drive before the flag and the frames after it) and not on the last tick. The 2D
    hash of the ticks outside the runs pins the server's picture: a different server stat 15 changes the hash there and
    nowhere else. No showmiss: the unpredicted frames are not predicted at all."""
    s = new_kpnp(kpnp_vehicle_stat_unpredicted, frames=DRIVE_FRAMES, twin=False)
    with_vehicle(s)
    in_vehicle(s, PM_BIKE, VEHICLE_START)
    with_meter(s)
    drive(s, 140)
    s.sv(21, "ps", "pm_flags", PMF_NO_PREDICTION)
    s.sv(24, "ps", "pm_flags", 0)
    s.cl(CL_PREDICT_OFF, "set cl_predict 0")
    s.hudstat_runs, s.hudstat_end, s.hudstat_levels, s.hudstat_stat = 2, False, 1, STAT_BOUND
    return s


@scene
def kpnp_vehicle_stat_demo() -> Scene:
    """kpnp_vehicle_stat, to be recorded and played as a KPNP demo (host/kpnpdemo.py): the live play predicts and its
    ticks hold hudstat=; the demo's play carries PMF_NO_PREDICTION and the recorded stat, so its layout shows the
    server's stat 15, the game's icon, and its ticks hold no hudstat= (the 2D hash of the demo's ticks pins the icon;
    the live play's, the meter's pictures)."""
    return meter_drive(kpnp_vehicle_stat_demo)


def speed_walk(s: Scene) -> None:
    """what both speed scenes share: the status bar's number, the server's stat 15, the player on the floor with
    gravity, and the walk"""
    s.sv(ENTER, "cs", "statusbar", 0, f"yb -24 xv 100 num 3 {STAT_BOUND}")
    s.sv(ENTER, "ps", "stat", STAT_BOUND, 777)
    s.sv(ENTER, "ps", "pm_type", "normal")
    s.sv(ENTER, "ps", "gravity", 800)
    s.sv(ENTER, "ps", "origin", 64, 128, 40)
    s.cl(140, "+forward")
    s.cl(190, "-forward")


@scene
def kpnp_hud_bind_speed() -> Scene:
    """A binding of the player's speed as a number, on a level with no movement module: stat 15 is bound in the normal
    movement type to the speed across the ground (SPEED, index 0, factor 1), the status bar shows it as a number
    (`num 3 15`, at the bottom, beside a HUD text element that says so), and the server's stat 15 is 777. The player
    stands, then walks forward from host frame 140 to 190 and is left to stop. Each client-state tick line holds
    hudstat=15,<speed>,-1 (a number's level is -1) in one run from the first predicted frame to the last: 0 while the
    player stands, rising step by step to the walking speed of 160 (cl_forwardspeed), at ten different speeds at least,
    then falling to 0 again; the status bar shows those and never the server's 777. The prediction misses nothing and
    the console has no line about a binding that is not used. No twin: hud_bind_p32 is the scene over protocol 32."""
    e = ENTER
    s = new_hud(kpnp_hud_bind_speed, frames=300)
    bind(s, 0, 0, STAT_BOUND, 0, HUD_BIND_SOURCE_SPEED, 0, HUD_BIND_KIND_NUMBER, 1, 0, 0, 0, 0, status=HUD_OK)
    speed_walk(s)
    s.cl(130, "set cl_showmiss 1")  # after the player is placed: a placement is not a miss
    s.never.append("prediction miss")
    s.never.append("KP_hud_binding")  # the client's and the server's lines for a binding that is not used
    s.state += [f" hudstat={STAT_BOUND},0,-1", f" hudstat={STAT_BOUND},160,-1"]
    s.hudstat_runs, s.hudstat_end, s.hudstat_levels, s.hudstat_stat = 1, True, SPEED_VALUES, STAT_BOUND
    hud(s, e, "hudshown", PLAYER, HUD_TEXT, status=HUD_OK)
    label = element(HUD_TEXT, HUD_TOP_LEFT, (8, 8, 160, 18))
    hud(s, e, "hudset", PLAYER, 1, *label, status=HUD_OK)
    hud(s, e, "hudtext", PLAYER, 1, 0, "speed, bound", status=HUD_OK)
    return s


@scene
def hud_bind_p32() -> Scene:
    """The speed binding of kpnp_hud_bind_speed with a protocol 32 client (hudtable): hudbind answers OK, as a binding
    belongs to the level, but a protocol 32 client is sent none: no tick holds hudstat=, and the status bar shows the
    server's stat 15, 777, while the player walks."""
    s = new(hud_bind_p32, frames=300)
    s.sv(0, "hudtable")
    bind(s, 0, 0, STAT_BOUND, 0, HUD_BIND_SOURCE_SPEED, 0, HUD_BIND_KIND_NUMBER, 1, 0, 0, 0, 0, status=HUD_OK)
    speed_walk(s)
    s.localtwin = False  # over KPNP the client is sent the binding and shows the speed
    s.hudstat_runs, s.hudstat_end, s.hudstat_levels, s.hudstat_stat = 0, False, 0, STAT_BOUND
    return s
