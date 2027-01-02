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
"""scene.py: writes renderer call recordings (refrec 1) with no engine: the synthetic scenes' builder."""

import math
import struct
from collections.abc import Mapping, Sequence
from typing import TypedDict

from gen.formats import Vec

RDF_UNDERWATER, RDF_NOWORLDMODEL = 1, 2
RDF_NOWORLDMODELALPHA = 64  # a view drawn over the 2D screen (the inventory's): no world, no screen clear

# the sizes the host line declares: those of the x86 engine the scenes stand for (ref_gl/ref.h; refdef_t up to gun_fov_y
# and to its end)
ENTITY_SIZE, REFDEF_RETAIL_SIZE, REFDEF_SIZE, IMPORT_SIZE = 236, 128, 136, 104

Colour = tuple[float, float, float]
Light = tuple[Vec, Vec, float]
KpExt = tuple[float, float, float, float]  # a dynamic light's kp_ext
# origin, colour, alpha and the particle type (0, plain, when left out)
Particle = tuple[Vec, int, float] | tuple[Vec, int, float, int]
Lightpaint = tuple[Vec, float, Vec]  # origin, radius, (intensity, red, green, blue)
Sample = tuple[float, int, int, int, float]


class Entity(TypedDict, total=False):
    model: str
    angles: Vec
    origin: Vec
    frame: int
    oldorigin: Vec | None
    oldframe: int | None
    backlerp: float
    skinnum: int
    lightstyle: int
    alpha: float
    skin: str
    flags: int
    renderfx2: int
    invisible_objects: int
    skinnum_parts: Sequence[int]
    has_parts: int
    anim: int
    light_indexes: Sequence[int]
    light_vecs: Vec
    light_colors: Vec
    light_intensities: Vec
    light_styles: Sequence[int]
    num_dir_lights: int
    light_orgs: Vec
    scale: float


class View(TypedDict, total=False):
    org: Vec
    ang: Vec
    fov_x: float
    fov_y: float
    x: int
    y: int
    w: int
    h: int
    blend: Vec


class AnimRequest(TypedDict, total=False):
    samples: Sequence[Sample]
    offset: Vec
    angles: Vec
    blendmode: int


class PoseRequest(TypedDict, total=False):
    """one pose of SetEntityPoses: its pieces (twelve numbers each), the source frame and the lighting origin"""

    pieces: Sequence["Matrix"]
    frame: int
    oldframe: int
    backlerp: float
    lightorigin: Vec | None


class LightRecord(TypedDict, total=False):
    """one light of SetLights (rlights.h), its members by name; a member left out is 0 (cookie: an image handle)"""

    kind: int
    flags: int
    cookie: str
    origin: Vec
    forward: Vec
    up: Vec
    color: Vec
    range: float
    cone: float
    cone_inner: float
    nearclip: float
    beam: float
    holder: int
    flare: float
    flare_size: float
    flare_origin: Vec


RLIGHT_POINT, RLIGHT_SPOT, RLIGHT_SHADOWS = 1, 2, 1


def light_fields(light: LightRecord) -> str:
    """a light line's fields, in rlight_t's order; a member left out is 0 (kind: a point light; cookie: none)"""
    zero = (0.0, 0.0, 0.0)
    return (
        f"kind={light.get('kind', RLIGHT_POINT)} flags={light.get('flags', 0)} cookie={light.get('cookie', '0')} "
        f"origin={vec(light.get('origin', zero))} forward={vec(light.get('forward', zero))} "
        f"up={vec(light.get('up', zero))} color={vec(light.get('color', zero))} range={f(light.get('range', 0.0))} "
        f"cone={f(light.get('cone', 0.0))} cone_inner={f(light.get('cone_inner', 0.0))} "
        f"nearclip={f(light.get('nearclip', 0.0))} beam={f(light.get('beam', 0.0))} holder={light.get('holder', 0)} "
        f"flare={f(light.get('flare', 0.0))} flare_size={f(light.get('flare_size', 0.0))} "
        f"flare_origin={vec(light.get('flare_origin', zero))}"
    )


Matrix = tuple[float, ...]  # a piece: three rows of (x, y, z, translation), a point of the model's frame -> the entity
IDENTITY: Matrix = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
RPOSE_HANDLE, RPOSE_LIGHTORIGIN = 0x8000, 1


def turn(axis: int, degrees: float, about: Vec = (0, 0, 0)) -> Matrix:
    """a piece that turns by degrees around an axis (0 x, 1 y, 2 z) through the point about"""
    c, s = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
    i, j = (axis + 1) % 3, (axis + 2) % 3
    r = [[1.0 if a == b else 0.0 for b in range(3)] for a in range(3)]
    r[i][i], r[i][j], r[j][i], r[j][j] = c, -s, s, c
    return tuple(v for a in range(3) for v in (*r[a], about[a] - sum(r[a][b] * about[b] for b in range(3))))


def scaled(m: Matrix, factors: Vec) -> Matrix:
    """a piece with its rows scaled (a negative factor mirrors it)"""
    return tuple(v for a in range(3) for v in (*(m[4 * a + b] * factors[a] for b in range(3)), m[4 * a + 3]))


def f(v: float) -> str:
    """a float as the recording writes it: %.9g, or its bits (b7fc00000) when it is not finite"""
    if not math.isfinite(v):
        return "b" + struct.pack(">f", v).hex()
    return f"{v:.9g}"


def vec(v: Vec) -> str:
    return ",".join(f(x) for x in v)


def q(s: str) -> str:
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def ints(v: Sequence[int]) -> str:
    return ",".join(str(x) for x in v)


ENT_DEFAULTS: Entity = {
    "model": "0",
    "angles": (0, 0, 0),
    "origin": (0, 0, 0),
    "frame": 0,
    "oldorigin": None,
    "oldframe": None,
    "backlerp": 0.0,
    "skinnum": 0,
    "lightstyle": 0,
    "alpha": 0.0,
    "skin": "0",
    "flags": 0,
    "renderfx2": 0,
    "invisible_objects": 0,
    "skinnum_parts": (0,) * 8,
    "has_parts": 0,
    "anim": 0,
    "light_indexes": (0, 0, 0),
    "light_vecs": (0,) * 9,
    "light_colors": (0,) * 9,
    "light_intensities": (0, 0, 0),
    "light_styles": (0, 0, 0),
    "num_dir_lights": 0,
    "light_orgs": (0,) * 9,
    "scale": 0.0,
}


class Scene:
    def __init__(
        self,
        name: str,
        *,
        caps: int = 1,
        retail: bool = False,
        data: Sequence[tuple[str, str]] = (),
        width: int = 640,
        height: int = 480,
        cvars: Mapping[str, str] | None = None,
    ) -> None:
        self.name, self.caps, self.retail, self.data = name, caps, retail, data
        self.width, self.height = width, height
        self.out: list[str] = []
        self.handles = 0
        self.frame_no = 0
        self.world = 0
        self.ends = 0  # every EndFrame, for scenes whose shots are counted that way (kpreplay --count-all)
        self.marks: list[int] = []
        self.time = 1.0
        self.ls_sent: dict[int, Colour] = {}
        self.blob: bytes | None = None
        self.cvars = {
            "gl_mode": "0",
            "vid_fullscreen": "0",
            "gl_driver": "opengl32",
            "vid_gamma": "1",
            "r_sfx_gametime": "1",
            "gl_swapinterval": "0",
            "vid_ref": "gl",
        }
        self.cvars.update(cvars or {})

    # ---- lines ----
    def line(self, s: str) -> None:
        self.out.append(s)

    def i(self, s: str) -> None:
        self.out.append("i " + s)

    def x(self, s: str) -> None:
        self.out.append("x " + s)

    def text(self) -> str:
        return "\n".join(self.out) + "\n"

    # ---- the session ----
    def start(self) -> None:
        """the header, the host line (retail: the engine connected through GetRefAPI, so with no extension; else through
        GetRefAPIEx with the scene's caps) and the game data the scene was made on (data: (file, SHA-256) pairs)"""
        self.line("refrec 1")
        if self.retail:
            host = f"api=retail arch=x86 entity_size={ENTITY_SIZE} refdef_size={REFDEF_RETAIL_SIZE} caps=0"
        else:
            host = (
                f"api=ex arch=x86 entity_size={ENTITY_SIZE} refdef_size={REFDEF_SIZE} "
                f"refdef_retail={REFDEF_RETAIL_SIZE} caps={self.caps} import_size={IMPORT_SIZE}"
            )
        self.line(f"host {host} generated={self.name}")
        for name, sha256 in self.data:
            self.line(f"data {q(name)} sha256={sha256}")
        self.line("fpu cw=007f mxcsr=00001fa0")
        self.init()

    def init(self) -> None:
        for k, v in self.cvars.items():
            self.i(f"Cvar_Get {q(k)} {q(v)} 0 -> {q(v)} value={_value(v)} mod=1 flags=0")
        self.i(f"Vid_GetModeInfo 0 -> 1 {self.width} {self.height}")
        self.i("QueryPerformanceFrequency -> 10000000")
        self.clock()
        self.x("Init -> 1")

    def restart(self) -> None:
        """a video restart as the engine does it: Shutdown, the library loaded again, Init"""
        self.x("Shutdown")
        self.line("load")
        self.init()

    def cvar(self, name: str, value: str) -> None:
        """the engine changes a cvar the renderer holds (between frames)"""
        self.cvars[name] = value
        self.line(self.cvar_line(name, value))

    def cvar_line(self, name: str, value: str) -> str:
        return f"cvar {q(name)} {q(value)} value={_value(value)} mod=1"

    def trace(self) -> None:
        """the renderer's frame trace over every frame of the scene (r_frametrace, set before the first frame): it
        writes each frame's counters when the last frame ends. The trace only reads, so the pictures are the same"""
        self.out.insert(self.out.index("frame 1"), self.cvar_line("r_frametrace", str(self.frame_no)))

    def clock(self) -> None:
        ms = int(self.time * 1000)
        self.i(f"timeGetTime -> {ms}")
        self.i(f"QueryPerformanceCounter -> {int(self.time * 10000000)}")

    # ---- registration ----
    def begin(self, mapname: str) -> None:
        """BeginRegistration, then the world model registered by its file name, as the engine does (CL_PrepRefresh)"""
        self.world = 0
        self.x(f"BeginRegistration {q(mapname)}")
        self.model(f"maps/{mapname}.bsp")

    def model(self, name: str) -> str:
        self.handles += 1
        self.x(f"RegisterModel {q(name)} -> m{self.handles}")
        return f"m{self.handles}"

    def missing_model(self, name: str) -> str:
        self.x(f"RegisterModel {q(name)} -> 0")
        return "0"

    def pic(self, name: str, call: str = "RegisterPic") -> str:
        self.handles += 1
        self.x(f"{call} {q(name)} -> i{self.handles}")
        return f"i{self.handles}"

    def skin(self, name: str) -> str:
        return self.pic(name, "RegisterSkin")

    def missing_skin(self, name: str) -> None:
        self.x(f"RegisterSkin {q(name)} -> 0")

    def image_rgba(
        self, name: str | None, width: int, height: int, rgba: bytes | None, flags: int = 0, *, made: bool = True
    ) -> str:
        """RegisterImageRGBA: an rgba line for each row of the pixels (width x height x 4 bytes, rows from the top),
        then the call; name or rgba None is sent as NULL. made: the renderer returns an image (a new handle), or NULL"""
        if rgba is not None:
            row = width * 4
            if rgba and len(rgba) != row * height:
                msg = f"image_rgba {name}: {len(rgba)} bytes of pixels for {width} x {height}"
                raise ValueError(msg)
            for k in range(len(rgba) // row if row > 0 else 0):
                self.line(f"rgba {k} {rgba[k * row : (k + 1) * row].hex()}")
        args = f"{q(name) if name is not None else 'null'} {width} {height} {flags}" + (" null" if rgba is None else "")
        if not made:
            self.x(f"RegisterImageRGBA {args} -> 0")
            return "0"
        self.handles += 1
        self.x(f"RegisterImageRGBA {args} -> i{self.handles}")
        return f"i{self.handles}"

    def model_skin(self, handle: str, name: str) -> None:
        self.x(f"RegisterModelSkin {handle} {q(name)}")

    def sky(self, name: str) -> None:
        self.x(f"SetSky {q(name)}")

    def end(self) -> None:
        self.x("EndRegistration")

    def anim_def(self, handle: str) -> None:
        """ModelAnimDef of a model that has an animation definition (the host checks that the renderer returns one)"""
        self.x(f"ModelAnimDef {handle} -> def")

    def drop(self, call: str, text: str) -> None:
        """a call during which the renderer stops the scene with ERR_DROP (the engine leaves the call)"""
        self.i(f"Sys_Error 1 {q(text)}")
        self.x(f"{call} -> error")

    # ---- frames ----
    def frame(
        self,
        view: View | None = None,
        ents: Sequence[Entity] = (),
        *,
        dlights: Sequence[Light] = (),
        particles: Sequence[Particle] = (),
        styles: Mapping[int, Colour] | None = None,
        twod: Sequence[str] = (),
        anims: Sequence[AnimRequest] | None = None,
        poses: tuple[Sequence[PoseRequest], Sequence[tuple[int, int]]] | None = None,
        lights: tuple[Sequence[LightRecord], Sequence[int]] | None = None,
        rdflags: int = 0,
        areabits: str | None = "ff" * 32,
        areabytes: int | None = None,
        gun_fov_y: float | None = None,
        dt: float = 0.1,
        extra_calls: Sequence[str] = (),
        worldmodel: bool = True,
        flare_dlights: Sequence[Light] = (),
        lightpaints: Sequence[Lightpaint] = (),
        weather: Sequence[Particle] = (),
        kp_ext: Sequence[KpExt] = (),
        shot: bool = False,
    ) -> None:
        """one frame: view = dict(org, ang, fov_x, fov_y, x, y, w, h, blend); ents: dicts of entity fields; twod:
        x-line texts drawn after RenderFrame, with the q2d data lines of Draw2DQuads before their call; anims: a list of
        request dicts (SetEntityAnims before RenderFrame) or None; poses: (poses, references) as for entity_poses, sent
        before RenderFrame, or None; lights: (lights, keys) as for scene_lights, sent after the poses, or None;
        areabytes: the length the host gives, when not that of areabits; kp_ext: the dlights' kp_ext, in their order
        (the rest 0)"""
        self.time += dt
        self.frame_no += 1
        self.clock()
        self.line(f"frame {self.frame_no}")
        self.x("BeginFrame 0")
        for c in extra_calls:
            self.x(c)
        if view is not None:
            v: View = {
                "org": (64, 128, 48),
                "ang": (0, 0, 0),
                "fov_x": 90.0,
                "fov_y": 73.7397953,
                "x": 0,
                "y": 0,
                "w": self.width,
                "h": self.height,
                "blend": (0, 0, 0, 0),
                **view,
            }
            self.frame_requests(anims, poses, lights)
            if not worldmodel:
                rdflags |= RDF_NOWORLDMODEL
            self.line(
                f"refdef x={v['x']} y={v['y']} width={v['w']} height={v['h']} fov_x={f(v['fov_x'])} "
                f"fov_y={f(v['fov_y'])} vieworg={vec(v['org'])} viewangles={vec(v['ang'])} blend={vec(v['blend'])} "
                f"time={f(self.time)} rdflags={rdflags} num_entities={len(ents)} num_dlights={len(dlights)} "
                f"num_particles={len(particles)} num_weather_particles={len(weather)} "
                f"num_flare_dlights={len(flare_dlights)} num_lightpaints={len(lightpaints)}"
                + ("" if self.retail else f" gun_fov_y={f(gun_fov_y if gun_fov_y is not None else v['fov_y'])}")
                + (
                    f" areabytes={len(areabits) // 2 if areabytes is None else areabytes}"
                    if areabits and self.caps & 8  # REFEX_HOST_AREABYTES
                    else ""
                )
                + f" areabits={areabits or '0'} lightstyles=1 entities=1 dlights=1 particles=1 weather_particles=1"
                " flare_dlights=1 lightpaints=1"
            )
            self.light_styles(styles or {})
            self.entities(ents)
            self.lights("dl", dlights, kp_ext)
            self.particles("p", particles)
            self.particles("wp", weather)
            self.lights("fl", flare_dlights)
            self.lightpaints(lightpaints)
            self.x("RenderFrame")
            if not rdflags & RDF_NOWORLDMODEL:
                self.world += 1
        for c in twod:
            if c.startswith("q2d "):
                self.line(c)  # a vertex of the next Draw2DQuads (a data line)
            else:
                self.x(c)
        self.x(f"EndFrame world={self.world}")
        self.ends += 1
        if shot:
            self.marks.append(self.ends)

    def frame_requests(
        self,
        anims: Sequence[AnimRequest] | None,
        poses: tuple[Sequence[PoseRequest], Sequence[tuple[int, int]]] | None,
        lights: tuple[Sequence[LightRecord], Sequence[int]] | None,
    ) -> None:
        """what a frame sends before its refdef, in the engine's order: the animations, the poses, the scene lights"""
        if anims is not None:
            self.entity_anims(anims)
        if poses is not None:
            self.entity_poses(*poses)
        if lights is not None:
            self.scene_lights(*lights)

    def entity_anims(self, anims: Sequence[AnimRequest]) -> None:
        for k, a in enumerate(anims):
            self.line(f"anim {k} {anim_fields(a)}")
        self.x(f"SetEntityAnims {len(anims)}")

    def entity_poses(self, poses: Sequence[PoseRequest], refs: Sequence[tuple[int, int]]) -> None:
        """SetEntityPoses: the poses (their pieces laid end to end in one list) and the references (pose, first piece)
        that an entity names with anim = RPOSE_HANDLE + its index"""
        pieces: list[Matrix] = []
        for k, p in enumerate(poses):
            origin = p.get("lightorigin")
            self.line(
                f"pose {k} first_piece={len(pieces)} num_pieces={len(p.get('pieces', ()))} frame={p.get('frame', 0)} "
                f"oldframe={p.get('oldframe', p.get('frame', 0))} backlerp={f(p.get('backlerp', 0.0))} "
                f"flags={RPOSE_LIGHTORIGIN if origin else 0} lightorigin={vec(origin or (0, 0, 0))}"
            )
            pieces += p.get("pieces", ())
        for k, m in enumerate(pieces):
            self.line(f"pp {k} m={vec(m)}")
        for k, (pose, first) in enumerate(refs):
            self.line(f"pref {k} pose={pose} first={first}")
        self.x(f"SetEntityPoses {len(pieces)} {len(poses)} {len(refs)}")

    def scene_lights(self, lights: Sequence[LightRecord], keys: Sequence[int] = ()) -> None:
        """SetLights: the scene's lights and the key of each entry of the next RenderFrame's entity list"""
        for k, light in enumerate(lights):
            self.line(f"light {k} {light_fields(light)}")
        for k, key in enumerate(keys):
            self.line(f"lkey {k} key={key}")
        self.x(f"SetLights {len(lights)} {len(keys)}")

    def pose_points(
        self,
        model: str,
        frame: int = 0,
        *,
        oldframe: int | None = None,
        backlerp: float = 0.0,
        with_: Sequence[str] = (),
    ) -> None:
        """ModelPosePoints of a model (and the other models of its body): the replay writes what the renderer gives
        into the hash file"""
        old = frame if oldframe is None else oldframe
        self.x(f"ModelPosePoints {model} {frame} {old} {f(backlerp)} {','.join(with_) or '-'}")

    def pose_binding(self, model: str, rule: str = "own", handle: str = "@", points: str = "@") -> None:
        """SetModelPoseBinding of a model from its last ModelPosePoints: the handle and the point count are numbers, or
        @ (the query's) and @+1; the rule is own (each point with its own piece), zblend (pieces 0 and 1, by height)
        or null (the arrays NULL)"""
        self.x(f"SetModelPoseBinding {model} {handle} {points} {rule}")

    def entities(self, ents: Sequence[Entity]) -> None:
        for k, e in enumerate(ents):
            self.line(f"ent {k} {ent_fields(e)}")

    def light_styles(self, styles: Mapping[int, Colour]) -> None:
        """the light styles that differ from the ones sent before (all 1 unless styles changes them)"""
        st = dict.fromkeys(range(256), (1.0, 1.0, 1.0))
        st.update(styles)
        for k in range(256):
            if self.ls_sent.get(k) != st[k]:
                r, g, b = st[k]
                self.line(f"ls {k} rgb={vec((r, g, b))} white={f(max(r, g, b))}")
                self.ls_sent[k] = st[k]

    def lights(self, tag: str, lights: Sequence[Light], kp_ext: Sequence[KpExt] = ()) -> None:
        for k, d in enumerate(lights):
            ext = ",".join(f(x) for x in kp_ext[k]) if k < len(kp_ext) else "0,0,0,0"
            self.line(f"{tag} {k} origin={vec(d[0])} color={vec(d[1])} intensity={f(d[2])} kp_ext={ext}")

    def particles(self, tag: str, particles: Sequence[Particle]) -> None:
        for k, (origin, colour, alpha, *kind) in enumerate(particles):
            ptype = kind[0] if kind else 0
            self.line(f"{tag} {k} origin={vec(origin)} color={colour} alpha={f(alpha)} kp_type={ptype} kp_extra=0")

    def lightpaints(self, lightpaints: Sequence[Lightpaint]) -> None:
        for k, lp in enumerate(lightpaints):
            self.line(f"lp {k} kp_unused0=0 origin={vec(lp[0])} radius={f(lp[1])} kp_param={vec(lp[2])}")


def _value(v: str) -> str:
    """a cvar's value field: the number its string holds, or 0"""
    try:
        number = float(v)
    except ValueError:
        return "0"
    return f(number)


def ent_fields(e: Entity) -> str:
    d: Entity = {**ENT_DEFAULTS, **e}
    origin = d["origin"]
    oldorigin = d["oldorigin"]
    oldframe = d["oldframe"]
    return (
        f"model={d['model']} angles={vec(d['angles'])} origin={vec(origin)} frame={d['frame']} "
        f"oldorigin={vec(origin if oldorigin is None else oldorigin)} "
        f"oldframe={d['frame'] if oldframe is None else oldframe} backlerp={f(d['backlerp'])} "
        f"skinnum={d['skinnum']} lightstyle={d['lightstyle']} alpha={f(d['alpha'])} skin={d['skin']} "
        f"flags={d['flags']} renderfx2={d['renderfx2']} invisible_objects={d['invisible_objects']} "
        f"skinnum_parts={ints(d['skinnum_parts'])} has_parts={d['has_parts']} anim={d['anim']} "
        f"ml.light_indexes={ints(d['light_indexes'])} ml.light_vecs={vec(d['light_vecs'])} "
        f"ml.light_colors={vec(d['light_colors'])} ml.light_intensities={vec(d['light_intensities'])} "
        f"ml.light_styles={ints(d['light_styles'])} ml.num_dir_lights={d['num_dir_lights']} "
        f"ml.light_orgs={vec(d['light_orgs'])} scale={f(d['scale'])} drawn=0"
    )


def anim_fields(a: AnimRequest) -> str:
    """a SetEntityAnims request: samples [(pos, first, count, flags, weight)], offset, angles, blendmode"""
    samples = a.get("samples", [])
    s = [*samples, *[(0, 0, 0, 0, 0)] * (4 - len(samples))]
    off, ang = a.get("offset", (0, 0, 0)), a.get("angles", (0, 0, 0))
    zeros = ",".join(["0"] * 8)
    return (
        f"num_samples={len(samples)} s.pos={vec([x[0] for x in s])} s.first={ints([x[1] for x in s])} "
        f"s.count={ints([x[2] for x in s])} s.flags={ints([x[3] for x in s])} s.weight={vec([x[4] for x in s])} "
        f"num_active=0 a.layer={zeros} a.weight={zeros} a.time={zeros} offset={vec(off)} angles={vec(ang)} "
        f"blendmode={a.get('blendmode', 0)} has_rigid={1 if any(off) or any(ang) else 0}"
    )
