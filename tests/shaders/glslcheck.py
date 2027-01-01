#!/usr/bin/env python3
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
"""glslcheck.py: compiles and links every renderer program (ref_gl/shaders) with glslangValidator, each variant the
renderer builds and each profile it builds it in (tests/README.md, "The shader check"). Each stage is put together as
ref_gl/gl_program.c does it. Fails on any message from glslang, on a fragment input the vertex stage does not write
with the same type and interpolation, on a name a shader tests with #ifdef or defined () that no listed variant of its
program defines, or that every one does, and on a source file no program uses."""

import argparse
import itertools
import re
import shutil
import subprocess
import sys
import tempfile
from collections.abc import Iterator
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SHADERS = ROOT / "ref_gl" / "shaders"
PALETTE = 64  # RM_PaletteSize's default (ref_gl/gl_rmskel.c), a skin variant's PALETTE_SIZE
MAX_DLIGHTS = 32  # ref_gl/ref.h
CONDITION = re.compile(r"^[ \t]*#[ \t]*(?:el)?if(?:n?def)?\b([^\n]*)", re.MULTILINE)  # what an #if line tests
DEFINE_NAME = re.compile(r"\b[A-Z][A-Z0-9_]*\b")
STAGE_DEFINES = {"KP_VERTEX", "KP_FRAGMENT"}  # gl_program.c's Prog_Compile330
# a declaration of what passes between the stages, in the preprocessed text: interpolation qualifiers, storage, type and
# names. smooth (the default) and invariant (which changes no value) are left out of the comparison
INTERFACE = re.compile(
    r"^[ \t]*(?:layout\s*\([^)]*\)\s*)?(?P<qualifiers>(?:(?:flat|smooth|noperspective|centroid|invariant)\s+)*)"
    r"(?P<storage>in|out|varying)\s+(?:(?:highp|mediump|lowp)\s+)?(?P<type>\w+)\s+(?P<names>[\w\s,\[\]]+?)\s*;",
    re.MULTILINE,
)
INTERPOLATION = {"flat", "noperspective", "centroid"}
# What gl_program.c's GLP_FmaDefines gives a driver that has fma, as the check compiles it. The extension line is left
# out, and two macros stand in for what it adds: fma, and "precise" (the model programs' position results). glslang
# versions differ in how much of GL_ARB_gpu_shader5 they take in GLSL 3.30. The KP_FMA branches are still compiled.
FMA = "#define KP_FMA 1\n#define fma(a, b, c) ((a) * (b) + (c))\n#define precise\n"
# a post pass's own fragment text, which a module gives (kppost.h): here the least one, after the pass prelude
MODULE_FRAGMENT = "void main ()\n{\n\tkp_FragColor = kp_Sample (kp_UV);\n}\n"


Parts = tuple[tuple[str, ...], tuple[str, ...]]  # the part files of a variant's vertex and fragment stages, in order


@dataclass(frozen=True)
class Program:
    """A program as its builder makes it: GLSL 1.20 (GLP_Build) or 3.30 (GLP_Build330), its two sources, whether the
    builder puts the fog part in front of them, whether it puts the fixed function's position in front of the GLSL 1.20
    vertex source, and the define lines of each variant. A GLSL 3.30 program is built with and without the fma lines.
    A program whose stages are lists of part files gives each variant's lists in parts instead of vert and frag."""

    name: str
    dialect: int
    vert: str
    frag: str
    fog: bool
    variants: tuple[str, ...]
    fixed: bool = False
    text: str = ""
    parts: tuple[Parts, ...] = ()


def defines(*names: str) -> str:
    return "".join(f"#define {n}\n" for n in names)


def base_variants() -> tuple[str, ...]:
    """gl_env.c's Env_Defines for each GLE_ combination."""
    return tuple(
        defines(*(n for bit, n in ((1, "GLE_TEXTURE 1"), (2, "GLE_REPLACE 1"), (4, "GLE_FOG 1")) if flags & bit))
        for flags in range(8)
    )


def relief_variants() -> tuple[str, ...]:
    """gl_rovl.c's OVL_BuildRelief: each kind's define after the fma lines (with and without), or after OVER_STYLES."""
    kinds = ("", defines("DETAIL"), defines("SPEC"))
    return tuple(lead + kind for lead in ("", FMA, defines("OVER_STYLES 1")) for kind in kinds)


def world_variants(*extra: str) -> tuple[str, ...]:
    """gl_rworld.c's RW_InitPrograms: MAX_DLIGHTS, then the program's own defines."""
    return tuple(defines(f"MAX_DLIGHTS {MAX_DLIGHTS}") + e for e in extra)


# gl_rmgpu.c's variant key bits (RMG_KEY_*) and pbr key bits (RMG_PBR_*)
KEY_LIGHT = 3
KEY_SHELL = 4
KEY_REFLECTION = 8
KEY_SIGHT_PER_VERTEX = 16
KEY_SHADOW_SHIFT = 5
KEY_SHADOW = 3 << KEY_SHADOW_SHIFT
KEY_HIGHLIGHT = 128
KEY_ENVIRONMENT = 256
KEY_METAL_TEXTURE = 512
KEY_SKIN = 1024
KEY_THREE_FRAMES = 2048
KEY_PROPS = 4096
KEY_DLIGHTS = 8192
KEY_GLTF_MATERIAL = 16384
PBR_SKIN = 1
PBR_THREE_FRAMES = 2
PBR_NORMAL_MAP = 4
PBR_OCCLUSION = 8

MODEL_LIGHTS = {
    "LIGHT_BASE": 0,
    "LIGHT_CONST": 1,
    "LIGHT_DIR": 2,
    "LIGHT_SMOOTH": 3,
    "SHADOW_MD2": 1 << KEY_SHADOW_SHIFT,
    "SHADOW_MDX": 2 << KEY_SHADOW_SHIFT,
    "SHADOW_MDX_DIR": 3 << KEY_SHADOW_SHIFT,
}
MODEL_FLAGS = {
    "SHELL": KEY_SHELL,
    "REFL": KEY_REFLECTION,
    "REFL_VLOS": KEY_SIGHT_PER_VERTEX,
    "HIGHLIGHT": KEY_HIGHLIGHT,
    "ENVIRONMENT": KEY_ENVIRONMENT,
    "METAL_TEXTURE": KEY_METAL_TEXTURE,
    "SKIN": KEY_SKIN,
    "THREE_FRAMES": KEY_THREE_FRAMES,
    "PROPS": KEY_PROPS,
    "DLIGHTS": KEY_DLIGHTS,
    "GLTF_MATERIAL": KEY_GLTF_MATERIAL,
}


def model_valid(light: str, on: frozenset[str]) -> bool:
    """The combinations RMG_Key can give."""
    shadow = light.startswith("SHADOW")
    rules = (
        (on & {"HIGHLIGHT", "ENVIRONMENT", "METAL_TEXTURE", "PROPS", "DLIGHTS", "GLTF_MATERIAL"} and shadow),
        ("ENVIRONMENT" in on and "HIGHLIGHT" not in on),
        ("METAL_TEXTURE" in on and "HIGHLIGHT" not in on),
        ("THREE_FRAMES" in on and "SKIN" in on),
        ("DLIGHTS" in on and ("PROPS" not in on or "SHELL" in on)),
        ("GLTF_MATERIAL" in on and on & {"SHELL", "REFL"}),
    )
    return not any(rules)


def model_key(light: str, on: frozenset[str]) -> int:
    return MODEL_LIGHTS[light] | sum(MODEL_FLAGS[f] for f in on)


def palette_define(key: int, bit: int) -> str:
    return f"#define PALETTE_SIZE {PALETTE}\n" if key & bit else ""


def model_defines(key: int) -> str:
    """gl_rmgpu.c's RMG_ProgramDefines."""
    return (
        ("#define HIGHLIGHT\n" if key & KEY_HIGHLIGHT else "")
        + ("#define ENVIRONMENT\n" if key & KEY_ENVIRONMENT else "")
        + ("#define GLTF_MATERIAL\n" if key & KEY_GLTF_MATERIAL else "")
        + palette_define(key, KEY_SKIN)
    )


POSE_PARTS = ("model_pose_frames.vert", "model_pose_three_frames.vert", "model_pose_skin.vert")
LIGHT_PARTS = (
    "model_light_shadedots.vert",
    "model_light_constant.vert",
    "model_light_directional.vert",
    "model_light_smooth.vert",
)


def pose_part(skin: int, three_frames: int) -> str:
    return POSE_PARTS[2 if skin else 1 if three_frames else 0]


def position_parts(key: int, props: int) -> list[str]:
    """gl_rmgpu.c's RMG_PositionParts."""
    return [
        "model_inputs.vert",
        pose_part(key & KEY_SKIN, key & KEY_THREE_FRAMES),
        ("model_props_default.vert", "model_props_uniform.vert")[props],
        ("model_place_none.vert", "model_place_shell.vert")[bool(key & KEY_SHELL)],
    ]


def surface_vertex_parts(key: int) -> list[str]:
    """gl_rmgpu.c's RMG_SurfaceVertexParts."""
    light = key & KEY_LIGHT
    parts = position_parts(key, bool(key & KEY_PROPS))
    if light in (0, 3):
        parts.append("model_light_smooth_term.vert")
    parts.append(LIGHT_PARTS[light])
    parts.append(("model_dlights_none.vert", "model_dlights_vertex.vert")[bool(key & KEY_DLIGHTS)])
    if key & KEY_REFLECTION:
        parts.append(("model_sight_entity.vert", "model_sight_vertex.vert")[bool(key & KEY_SIGHT_PER_VERTEX)])
    parts.append(("model_texcoords_skin.vert", "model_texcoords_reflection.vert")[bool(key & KEY_REFLECTION)])
    if key & KEY_HIGHLIGHT:
        parts.append("model_highlight.vert")
    parts.append("model_surface_color.vert")
    return parts


def surface_fragment_parts(key: int) -> list[str]:
    """gl_rmgpu.c's RMG_SurfaceFragmentParts."""
    parts = ["model_texture_transform.frag"] if key & KEY_GLTF_MATERIAL else []
    parts.append(("model_material_plain.frag", "model_material_gltf.frag")[bool(key & KEY_GLTF_MATERIAL)])
    if key & KEY_ENVIRONMENT:
        parts.append(("model_props_default.frag", "model_props_uniform.frag")[bool(key & KEY_PROPS)])
    if key & KEY_HIGHLIGHT:
        metal = ("model_metal_constant.frag", "model_metal_texture.frag")[bool(key & KEY_METAL_TEXTURE)]
        environment = ("model_environment_none.frag", "model_environment_map.frag")[bool(key & KEY_ENVIRONMENT)]
        parts += [metal, "model_highlight.frag", environment]
    parts.append("model_surface_color.frag")
    return parts


def model_parts(key: int) -> Parts:
    """gl_rmgpu.c's RMG_ProgramParts: the shadow bits make the shadow kind whatever the shell bit says (the shell bit
    then only picks the shell placement), else the shell bit makes the shell kind."""
    if key & KEY_SHADOW:
        styles = ("model_shadow_md2", "model_shadow_mdx", "model_shadow_mdx_directional")
        shadow = styles[((key & KEY_SHADOW) >> KEY_SHADOW_SHIFT) - 1]
        return (*position_parts(key, 0), shadow + ".vert", "model_shadow.vert"), ("model_shadow.frag",)
    if key & KEY_SHELL:
        return (*surface_vertex_parts(key), "model_surface.vert"), ("model_shell.frag",)
    return (*surface_vertex_parts(key), "model_surface.vert"), (*surface_fragment_parts(key), "model_surface.frag")


Combo = tuple[str, frozenset[str]]  # a light or shadow of MODEL_LIGHTS and the flags that are on


def pairwise_combos(lights: tuple[str, ...], flags: tuple[str, ...]) -> list[Combo]:
    """A set of the valid combinations of one of lights and some of flags in which every two options that can go
    together do at least once: each light with every flag it can take, then greedy picks from the valid combinations.
    All of them would be a sweep."""
    combos = [
        (light, frozenset(c))
        for light in lights
        for n in range(len(flags) + 1)
        for c in itertools.combinations(flags, n)
        if model_valid(light, frozenset(c))
    ]

    def facts(combo: Combo) -> list[tuple[str, bool]]:
        light, on = combo
        return [(light, True)] + [(f, f in on) for f in flags]

    def pairs(combo: Combo) -> set[tuple[tuple[str, bool], tuple[str, bool]]]:
        return set(itertools.combinations(facts(combo), 2))

    wanted = {pair for c in combos for pair in pairs(c)}
    chosen = [max((c for c in combos if c[0] == light), key=lambda c: len(c[1])) for light in lights]
    for c in chosen:
        wanted -= pairs(c)
    while wanted:
        best = max(combos, key=lambda c: len(pairs(c) & wanted))
        chosen.append(best)
        wanted -= pairs(best)
    return chosen


def model_variants() -> tuple[tuple[str, Parts], ...]:
    """gl_rmgpu.c's RMG_Program for the surface, shell and shadow kinds, pairwise over the key's options."""
    keys = [model_key(light, on) for light, on in pairwise_combos(tuple(MODEL_LIGHTS), tuple(MODEL_FLAGS))]
    return tuple((model_defines(key), model_parts(key)) for key in keys)


# The options of the model light kind's key (gl_rmgpu.c's RMG_LightKey): those of a lit base draw. No light pass is
# drawn over a shell, a reflection pass or a planar shadow, so those have no bit.
LIGHT_PASS_FLAGS = (
    "HIGHLIGHT",
    "ENVIRONMENT",
    "METAL_TEXTURE",
    "SKIN",
    "THREE_FRAMES",
    "PROPS",
    "DLIGHTS",
    "GLTF_MATERIAL",
)


def light_pass_parts(key: int) -> Parts:
    """The light kind over a base draw of surface key key: the surface kind's parts, then the scene lights' parts, then
    its mains."""
    return (*surface_vertex_parts(key), "model_light_pass.vert"), (
        *surface_fragment_parts(key),
        "scene_lights.frag",
        "model_scene_lights.frag",
        "model_light_pass.frag",
    )


def light_pass_variants() -> tuple[tuple[str, Parts], ...]:
    """The light kind's programs, pairwise over its key's options; its defines are the surface kind's for the same
    options."""
    lights = tuple(light for light in MODEL_LIGHTS if light.startswith("LIGHT"))
    keys = [model_key(light, on) for light, on in pairwise_combos(lights, LIGHT_PASS_FLAGS)]
    return tuple((model_defines(key), light_pass_parts(key)) for key in keys)


def pbr_parts(key: int) -> Parts:
    """gl_rmgpu.c's RMG_PbrProgramParts."""
    vert = ["model_inputs.vert", pose_part(key & PBR_SKIN, key & PBR_THREE_FRAMES)]
    vert += ["model_pbr_normal_map.vert"] if key & PBR_NORMAL_MAP else []
    frag = [
        "model_texture_transform.frag",
        "model_color_space.frag",
        "model_material_gltf.frag",
        "model_pbr_surface.frag",
        ("model_pbr_normal_vertex.frag", "model_pbr_normal_map.frag")[bool(key & PBR_NORMAL_MAP)],
        "model_pbr_brdf.frag",
        "model_pbr_lights.frag",
        "model_pbr_finish.frag",
        ("model_pbr_occlusion_none.frag", "model_pbr_occlusion_map.frag")[bool(key & PBR_OCCLUSION)],
        "model_pbr_color.frag",
        "model_pbr.frag",
    ]
    return (*vert, "model_pbr.vert"), tuple(frag)


def pbr_variants() -> tuple[tuple[str, Parts], ...]:
    """gl_rmgpu.c's RMG_PbrProgram: every combination RMG_PbrKey can give (three frames only without skin)."""
    return tuple(
        (("#define NORMAL_MAP\n" if key & PBR_NORMAL_MAP else "") + palette_define(key, PBR_SKIN), pbr_parts(key))
        for key in range(16)
        if not key & PBR_SKIN or not key & PBR_THREE_FRAMES
    )


def pbr_light_pass_variants() -> tuple[tuple[str, Parts], ...]:
    """The pbr light kind: RMG_PbrKey's key, defines and vertex parts; the pbr fragment parts with the scene lights'
    parts and its own main in place of model_pbr.frag."""
    lights = ("scene_lights.frag", "model_scene_lights.frag", "model_pbr_light_pass.frag")
    return tuple((define_lines, (vert, (*frag[:-1], *lights))) for define_lines, (vert, frag) in pbr_variants())


# gl_rmgpu.c's depth kind key bits (RMG_DEPTH_*)
DEPTH_SKIN = 1
DEPTH_THREE_FRAMES = 2
DEPTH_GLTF_MATERIAL = 4


def depth_parts(key: int) -> Parts:
    """The depth kind: the position as the other kinds place it, the skin's coordinates and the material's texture
    coordinate for the alpha mask, then its mains."""
    surface = (KEY_SKIN if key & DEPTH_SKIN else 0) | (KEY_THREE_FRAMES if key & DEPTH_THREE_FRAMES else 0)
    gltf = key & DEPTH_GLTF_MATERIAL
    frag = ["model_texture_transform.frag", "model_material_gltf.frag"] if gltf else ["model_material_plain.frag"]
    vert = [*position_parts(surface, 0), "model_texcoords_skin.vert"]
    return (*vert, "model_depth.vert"), (*frag, "model_depth.frag")


def depth_variants() -> tuple[tuple[str, Parts], ...]:
    """The depth kind's programs, every combination its key can give: skin, three frames (not with skin), the glTF
    material (the base colour texture's transform, for the alpha mask). A skin's palette is its only define."""
    return tuple(
        (palette_define(key, DEPTH_SKIN), depth_parts(key))
        for key in range(8)
        if not key & DEPTH_SKIN or not key & DEPTH_THREE_FRAMES
    )


def parts_program(name: str, variants: tuple[tuple[str, Parts], ...]) -> Program:
    """A GLSL 3.30 program each of whose variants gives its defines and its part files."""
    define_lines, parts = zip(*variants, strict=True)
    return Program(name, 330, "", "", fog=False, variants=define_lines, parts=parts)


WORLD_PAGE_PLACE = "world_page_place.vert"
WORLD_STYLES_PLACE = "world_styles_place.vert"


def world_program(name: str, parts: Parts, *extra: str) -> Program:
    """A program of gl_rworld.c's rw_progtext: the same part files for each of its variants (world_variants)."""
    return parts_program(name, tuple((define_lines, parts) for define_lines in world_variants(*extra)))


def world_light_parts(place: str, color: str, form: str) -> Parts:
    """A world light program: the base program's placement and colour, the scene lights' part, the light's form and
    its main."""
    return (place, "world_light.vert"), (color, "scene_lights.frag", form, "world_light.frag")


PROGRAMS = (
    Program("base", 330, "base.vert", "base.frag", fog=False, variants=base_variants()),
    Program(
        "fx",
        120,
        "fx.vert",
        "fx.frag",
        fog=True,
        variants=("", defines("TEX"), defines("SOFT"), defines("TEX", "SOFT")),
    ),
    Program("post_bloom_prefilter", 330, "post.vert", "post_bloom_prefilter.frag", fog=False, variants=("",)),
    Program("post_bloom_down", 330, "post.vert", "post_bloom_down.frag", fog=False, variants=("",)),
    Program("post_bloom_up", 330, "post.vert", "post_bloom_up.frag", fog=False, variants=("",)),
    Program(
        "post_composite",
        330,
        "post.vert",
        "post_composite.frag",
        fog=False,
        variants=("", defines("BLOOM"), defines("ADD")),
    ),
    Program(
        "post_bloom_emissive", 330, "post_bloom_emissive.vert", "post_bloom_emissive.frag", fog=False, variants=("",)
    ),
    parts_program("model", model_variants()),
    parts_program("model_pbr", pbr_variants()),
    parts_program("model_light", light_pass_variants()),
    parts_program("model_pbr_light", pbr_light_pass_variants()),
    parts_program("model_depth", depth_variants()),
    Program("overlay_water", 120, "overlay_water.vert", "overlay_water.frag", fog=True, variants=("",)),
    Program("overlay_ripples", 120, "overlay_ripples.vert", "overlay_ripples.frag", fog=True, variants=("",)),
    Program(
        "overlay_relief",
        120,
        "overlay_relief.vert",
        "overlay_relief.frag",
        fog=True,
        variants=relief_variants(),
        fixed=True,
    ),
    world_program(
        "world",
        ((WORLD_PAGE_PLACE, "world_page.vert"), ("world_page_color.frag", "world_page.frag")),
        "",
        defines("WL_PAGE_ONLY 1"),
    ),
    world_program("world_flat", ((WORLD_PAGE_PLACE, "world_page.vert"), ("world_flat.frag",)), ""),
    world_program(
        "world_styles",
        ((WORLD_STYLES_PLACE, "world_styles.vert"), ("world_styles_color.frag", "world_styles.frag")),
        "",
        defines("WL_PROPS 1"),
    ),
    Program(
        "world_reflect",
        330,
        "world_reflect.vert",
        "world_reflect.frag",
        fog=False,
        variants=world_variants("", defines("OVER_STYLES 1")),
    ),
    world_program("world_outline", ((WORLD_PAGE_PLACE, "world_page.vert"), ("world_outline.frag",)), ""),
    world_program("world_sky", ((WORLD_PAGE_PLACE, "world_page.vert"), ("world_sky.frag",)), ""),
    world_program(
        "world_light",
        world_light_parts(WORLD_PAGE_PLACE, "world_page_color.frag", "world_light_form_fixed.frag"),
        "",
        defines("WL_PAGE_ONLY 1"),
    ),
    world_program(
        "world_light_styles",
        world_light_parts(WORLD_STYLES_PLACE, "world_styles_color.frag", "world_light_form_styles.frag"),
        "",
        defines("WL_PROPS 1"),
    ),
    world_program("world_depth", (("world_depth.vert",), ("world_depth.frag",)), ""),
    parts_program("light_beam", (("", (("light_beam.vert",), ("scene_lights.frag", "light_beam.frag"))),)),
    Program("selftest", 120, "selftest.vert", "selftest.frag", fog=False, variants=(defines("SELFTEST 1"),)),
    Program("selftest330", 330, "selftest_block.vert", "selftest_block.frag", fog=False, variants=("",)),
    Program("selftest_alpha", 330, "selftest_block.vert", "selftest_alpha.frag", fog=False, variants=("",)),
    Program("selftest_target", 330, "selftest_target.vert", "selftest_target.frag", fog=False, variants=("",)),
    Program(
        "post_pass",
        330,
        "post_pass.vert",
        "post_pass_prelude",
        fog=False,
        variants=("",),
        text=MODULE_FRAGMENT,
    ),
)


def read(name: str) -> str:
    return (SHADERS / f"{name}.glsl").read_text(encoding="utf-8")


def stage_text(program: Program, stage: str, profile: str, index: int) -> str:
    """One stage's text as gl_program.c puts it together (Prog_Compile, Prog_Compile330); a GLSL 3.30 profile is compat
    or core, with "+fma" when the driver has fma."""
    variant = program.variants[index]
    if program.parts:
        source = "".join(read(part) for part in program.parts[index][0 if stage == "vert" else 1])
    else:
        source = read(program.vert if stage == "vert" else program.frag)
    if stage != "vert":
        source += program.text
    if program.fixed and stage == "vert":
        source = read("fixed_transform") + source
    if program.fog:
        source = read("fog_vertex" if stage == "vert" else "fog_fragment") + source
    if program.dialect == 120:  # noqa: PLR2004
        return "#version 120\n" + variant + source
    context = profile.partition("+")[0]
    return (
        f"#version 330 {'core' if context == 'core' else 'compatibility'}\n"
        + (FMA if profile.endswith("+fma") else "")
        + ("#define KP_VERTEX 1\n" if stage == "vert" else "#define KP_FRAGMENT 1\n")
        + read("prelude_common")
        + read(f"prelude_{context}")
        + (read("fixed_transform") if context == "compat" and stage == "vert" else "")
        + variant
        + source
    )


@dataclass(frozen=True)
class Job:
    program: Program
    profile: str
    index: int
    variant: str


def jobs() -> Iterator[Job]:
    for program in PROGRAMS:
        for profile in ("compat", "compat+fma", "core", "core+fma") if program.dialect == 330 else ("-",):  # noqa: PLR2004
            for index, variant in enumerate(program.variants):
                yield Job(program, profile, index, variant)


def stage_interface(glslang: str, path: str, stage: str) -> dict[str, str]:
    """What a stage passes between the stages, from its preprocessed text: the vertex stage's outputs or the fragment
    stage's inputs, each name with its type and interpolation qualifiers."""
    result = subprocess.run([glslang, "-E", path], capture_output=True, text=True, check=False)  # noqa: S603
    word = "out" if stage == "vert" else "in"
    found: dict[str, str] = {}
    for m in INTERFACE.finditer(result.stdout):
        if m.group("storage") in (word, "varying"):
            for name in m.group("names").split(","):
                qualifiers = [q for q in m.group("qualifiers").split() if q in INTERPOLATION]
                found[name.strip()] = " ".join([*qualifiers, m.group("type")])
    return found


def glslang_messages(glslang: str, files: list[str]) -> list[str]:
    """glslang's messages on compiling and linking the two stages, empty when there are none."""
    result = subprocess.run([glslang, "-l", *files], capture_output=True, text=True, check=False)  # noqa: S603
    messages = [line for line in result.stdout.splitlines() + result.stderr.splitlines() if line.strip()]
    # glslang names each file it reads; that alone is not a message
    names = set(files) | {Path(f).name for f in files}
    messages = [line for line in messages if line.strip() not in names]
    if result.returncode and not messages:
        messages = [f"glslang exit status {result.returncode}"]
    return messages


def interface_messages(glslang: str, files: list[str]) -> list[str]:
    """A fragment input the vertex stage does not write, or writes with another type or interpolation."""
    outputs, inputs = stage_interface(glslang, files[0], "vert"), stage_interface(glslang, files[1], "frag")
    return [
        f"fragment input {name} ({kind}): the vertex stage writes {outputs.get(name, 'no such output')}"
        for name, kind in sorted(inputs.items())
        if outputs.get(name) != kind
    ]


def write_stages(stem: Path, vert: str, frag: str) -> list[str]:
    files: list[str] = []
    for stage, text in (("vert", vert), ("frag", frag)):
        path = Path(f"{stem}.{stage}")
        path.write_text(text, encoding="utf-8", newline="\n")
        files.append(str(path))
    return files


def run(glslang: str, folder: Path, job: Job) -> str:
    """Compiles and links one variant and compares its stages' interface; returns the problems, empty when none."""
    stem = folder / f"{job.program.name}.{job.profile}.{job.index}"
    files = write_stages(
        stem,
        stage_text(job.program, "vert", job.profile, job.index),
        stage_text(job.program, "frag", job.profile, job.index),
    )
    messages = glslang_messages(glslang, files) or interface_messages(glslang, files)
    if messages:
        what = f"{job.program.name} ({job.profile}) variant {job.index}: {job.variant.strip() or 'no defines'}"
        return what.replace("\n", ", ") + "\n" + "\n".join(messages)
    return ""


def self_test(glslang: str, folder: Path) -> str:
    """The check on a pair whose fragment stage reads one input with the wrong type and one the vertex stage lacks: both
    must be reported. Says whether glslang's own link step reported them too."""
    files = write_stages(
        folder / "selftest_mismatch",
        "#version 330 core\nout vec2 v_a;\nvoid main ()\n{\n\tv_a = vec2 (0.0);\n\tgl_Position = vec4 (0.0);\n}\n",
        "#version 330 core\nin vec3 v_a;\nin float v_b;\nout vec4 c;\nvoid main ()\n{\n\tc = vec4 (v_a, v_b);\n}\n",
    )
    linked = glslang_messages(glslang, files)
    found = interface_messages(glslang, files)
    print(
        f"self-test: the interface comparison reports {len(found)} of 2 mismatches; glslang's link step reports "
        f"{'them' if linked else 'nothing'}"
    )
    return "" if len(found) == 2 else "self-test: the interface comparison missed a mismatch"  # noqa: PLR2004


def parts_of(program: Program, index: int) -> list[str]:
    """The source files one variant of a program is put together from."""
    parts = [*program.parts[index][0], *program.parts[index][1]] if program.parts else [program.vert, program.frag]
    parts += ["fog_vertex", "fog_fragment"] if program.fog else []
    if program.dialect == 330:  # noqa: PLR2004
        parts += ["prelude_common", "prelude_compat", "prelude_core", "fixed_transform"]
    return parts + (["fixed_transform"] if program.fixed else [])


def table_problems() -> list[str]:
    """The source files no program uses, and the names a source file tests that no variant using it defines, or that
    every one does (a GLSL 3.30 program's variants counted with and without the fma lines)."""
    variants_of: dict[str, list[str]] = {}
    for program in PROGRAMS:
        leads = ("", FMA) if program.dialect == 330 else ("",)  # noqa: PLR2004
        for index, variant in enumerate(program.variants):
            for part in parts_of(program, index):
                variants_of.setdefault(part, []).extend(variant + lead for lead in leads)
    problems = [
        f"{path.name}: no program uses it" for path in sorted(SHADERS.glob("*.glsl")) if path.stem not in variants_of
    ]
    for part, variants in sorted(variants_of.items()):
        tested: set[str] = set()
        for condition in CONDITION.findall(read(part)):
            tested |= set(DEFINE_NAME.findall(condition.split("//")[0]))
        for name in sorted(tested - STAGE_DEFINES):
            on = [re.search(rf"#define {name}\b", v) is not None for v in variants]
            if not any(on):
                problems.append(f"{part}.glsl: no variant of a program that uses it defines {name}")
            elif all(on) and len(on) > 1:
                problems.append(f"{part}.glsl: every variant of the programs that use it defines {name}")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--glslang", default="glslangValidator", help="the glslangValidator to run")
    args = parser.parse_args()

    if not shutil.which(args.glslang):
        print(f'{args.glslang} not found: install glslang (tests/README.md, "The shader check")', file=sys.stderr)
        return 1
    failures = table_problems()
    all_jobs = list(jobs())
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor() as pool:
        failures += [m for m in [self_test(args.glslang, Path(tmp))] if m]
        failures += [m for m in pool.map(lambda j: run(args.glslang, Path(tmp), j), all_jobs) if m]
    for failure in failures:
        print(failure, file=sys.stderr)
    print(f"{len(all_jobs)} program variants compiled and linked, {len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
