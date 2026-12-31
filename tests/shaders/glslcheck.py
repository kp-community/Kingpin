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
PALETTE = 64  # RM_PaletteSize's default (ref_gl/gl_rmskel.c), the PAL of a SKIN variant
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
# What gl_program.c's GLP_FmaDefines gives a driver that has fma, as the check compiles it: glslang supports
# GL_ARB_gpu_shader5 only in part and has no fma before GLSL 4.00, so a macro of the same form stands in for fma and the
# KP_FMA branches are still compiled.
FMA = "#define KP_FMA 1\n#define fma(a, b, c) ((a) * (b) + (c))\n"
# a post pass's own fragment text, which a module gives (kppost.h): here the least one, after the pass prelude
MODULE_FRAGMENT = "void main ()\n{\n\tkp_FragColor = kp_Sample (kp_UV);\n}\n"


@dataclass(frozen=True)
class Program:
    """A program as its builder makes it: GLSL 1.20 (GLP_Build) or 3.30 (GLP_Build330), its two sources, whether the
    builder puts the fog part in front of them, whether it puts the fixed function's position in front of the GLSL 1.20
    vertex source, and the define lines of each variant. A GLSL 3.30 program is built with and without the fma lines."""

    name: str
    dialect: int
    vert: str
    frag: str
    fog: bool
    variants: tuple[str, ...]
    fixed: bool = False
    text: str = ""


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


# the model program's options (gl_rmgpu.c, RMG_Key and RMG_Program): the light or the shadow, then the flags
MODEL_LIGHTS = ("LIGHT_BASE", "LIGHT_CONST", "LIGHT_DIR", "LIGHT_SMOOTH", "SHADOW_MD2", "SHADOW_MDX", "SHADOW_MDX_DIR")
MODEL_FLAGS = ("SHELL", "REFL", "REFL_VLOS", "SPEC", "ENV", "MR", "SKIN", "BLEND3", "PROPS", "DLIGHTS", "MATX")


def model_valid(light: str, on: frozenset[str]) -> bool:
    """The combinations RMG_Key can give."""
    shadow = light.startswith("SHADOW")
    rules = (
        (on & {"SPEC", "ENV", "MR", "PROPS", "DLIGHTS", "MATX"} and shadow),
        ("ENV" in on and "SPEC" not in on),
        ("MR" in on and "SPEC" not in on),
        ("BLEND3" in on and "SKIN" in on),
        ("DLIGHTS" in on and ("PROPS" not in on or "SHELL" in on)),
        ("MATX" in on and on & {"SHELL", "REFL"}),
    )
    return not any(rules)


def model_variant(light: str, on: frozenset[str]) -> str:
    names = [light] + [f for f in MODEL_FLAGS if f in on]
    return defines(*(f"SKIN\n#define PAL {PALETTE}" if n == "SKIN" else n for n in names))


def model_variants() -> tuple[str, ...]:
    """A set of the program's combinations in which every two options that can go together do at least once: each light
    with every flag it can take, then greedy picks from the valid combinations. All of them would be a sweep."""
    combos = [
        (light, frozenset(c))
        for light in MODEL_LIGHTS
        for n in range(len(MODEL_FLAGS) + 1)
        for c in itertools.combinations(MODEL_FLAGS, n)
        if model_valid(light, frozenset(c))
    ]

    def facts(combo: tuple[str, frozenset[str]]) -> list[tuple[str, bool]]:
        light, on = combo
        return [(light, True)] + [(f, f in on) for f in MODEL_FLAGS]

    def pairs(combo: tuple[str, frozenset[str]]) -> set[tuple[tuple[str, bool], tuple[str, bool]]]:
        return set(itertools.combinations(facts(combo), 2))

    wanted = {pair for c in combos for pair in pairs(c)}
    chosen = [max((c for c in combos if c[0] == light), key=lambda c: len(c[1])) for light in MODEL_LIGHTS]
    for c in chosen:
        wanted -= pairs(c)
    while wanted:
        best = max(combos, key=lambda c: len(pairs(c) & wanted))
        chosen.append(best)
        wanted -= pairs(best)
    return tuple(model_variant(light, on) for light, on in chosen)


def pbr_variants() -> tuple[str, ...]:
    """gl_rmgpu.c's RMG_PbrProgram: every combination RMG_PbrKey can give (BLEND3 only without SKIN)."""
    out: list[str] = []
    for key in range(16):
        if key & 1 and key & 2:
            continue
        names = [
            n for bit, n in ((1, f"SKIN\n#define PAL {PALETTE}"), (2, "BLEND3"), (4, "NMAP"), (8, "OCC")) if key & bit
        ]
        out.append(defines(*names))
    return tuple(out)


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
    Program("model", 120, "model.vert", "model.frag", fog=True, variants=model_variants()),
    Program("model_pbr", 120, "model_pbr.vert", "model_pbr.frag", fog=True, variants=pbr_variants()),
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
    Program(
        "world",
        330,
        "world_page.vert",
        "world_page.frag",
        fog=False,
        variants=world_variants("", defines("WL_PAGE_ONLY 1")),
    ),
    Program("world_flat", 330, "world_page.vert", "world_flat.frag", fog=False, variants=world_variants("")),
    Program(
        "world_styles",
        330,
        "world_styles.vert",
        "world_styles.frag",
        fog=False,
        variants=world_variants("", defines("WL_PROPS 1")),
    ),
    Program(
        "world_reflect",
        330,
        "world_reflect.vert",
        "world_reflect.frag",
        fog=False,
        variants=world_variants("", defines("OVER_STYLES 1")),
    ),
    Program("world_outline", 330, "world_page.vert", "world_outline.frag", fog=False, variants=world_variants("")),
    Program("world_sky", 330, "world_page.vert", "world_sky.frag", fog=False, variants=world_variants("")),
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


def stage_text(program: Program, stage: str, profile: str, variant: str) -> str:
    """One stage's text as gl_program.c puts it together (Prog_Compile, Prog_Compile330); a GLSL 3.30 profile is compat
    or core, with "+fma" when the driver has fma."""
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
        stage_text(job.program, "vert", job.profile, job.variant),
        stage_text(job.program, "frag", job.profile, job.variant),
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


def parts_of(program: Program) -> list[str]:
    """The source files a program is put together from."""
    parts = [program.vert, program.frag] + (["fog_vertex", "fog_fragment"] if program.fog else [])
    if program.dialect == 330:  # noqa: PLR2004
        parts += ["prelude_common", "prelude_compat", "prelude_core", "fixed_transform"]
    return parts + (["fixed_transform"] if program.fixed else [])


def table_problems() -> list[str]:
    """The source files no program uses, and the names a source file tests that no variant of the programs using it
    defines, or that every one does (a GLSL 3.30 program's variants counted with and without the fma lines)."""
    variants_of: dict[str, list[str]] = {}
    for program in PROGRAMS:
        leads = ("", FMA) if program.dialect == 330 else ("",)  # noqa: PLR2004
        variants = [v + lead for v in program.variants for lead in leads]
        for part in parts_of(program):
            variants_of.setdefault(part, []).extend(variants)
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
