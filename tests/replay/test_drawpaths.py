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
"""test_drawpaths.py: the draw-path check's rules on made-up sources, and the map's completeness (CTest
replay.drawpaths_selftest)."""

import tempfile
import unittest
from pathlib import Path

import drawpaths_check as dc
import refsource
import run
from gen import drawcvars, drawpaths
from scenes import SceneSpec

REPO = Path(__file__).resolve().parents[2]
SHARED_H = "#define SURF_SKY 0x4\n#define SURF_ALPHA 0x1000\n#define SURF_NEW 0x20000\n#define RF_TRANSLUCENT 32\n"
MODEL_H = "#define SURF_DRAWSKY 4\n#define SURF_BOTH (SURF_NEW | SURF_ALPHA)\n"
FUNC = "void %s(void)\n{\n\tx = %s;\n}\n"


def tree(root: Path, **files: str) -> Path:
    """a made-up repository: the two headers, and each keyword's text as ref_gl/<keyword>.c"""
    (root / "game").mkdir()
    (root / "ref_gl").mkdir()
    (root / "game/q_shared.h").write_text(SHARED_H)
    (root / "ref_gl/gl_model.h").write_text(MODEL_H)
    for name, text in files.items():
        (root / "ref_gl" / f"{name}.c").write_text(text)
    return root


def spec(name: str, **fields: object) -> SceneSpec:
    base: dict[str, object] = {
        "name": name,
        "group": "drawpaths",
        "expect": "x",
        "shots": [1],
        "caps": 0,
        "game": "generated",
        "api": "ex",
        "refuses": "",
        "build": lambda _scene: None,
        "doc": "",
    }
    return SceneSpec(**(base | fields))  # type: ignore[arg-type]


def row(role: drawcvars.Role, default: str = "1", proof: drawcvars.CvarProof = None) -> drawcvars.CvarRow:
    return drawcvars.CvarRow(role, default, "a reason", proof)


class TempTest(unittest.TestCase):
    def setUp(self) -> None:
        holder = tempfile.TemporaryDirectory()
        self.addCleanup(holder.cleanup)
        self.root = Path(holder.name)

    def write_sources(self, **files: str) -> Path:
        return tree(self.root, **files)

    def surface(self, roles: dict[str, drawpaths.FlagRole] | None = None, texinfo: tuple[str, ...] = ()) -> list[str]:
        covered = dc.kind_flags(refsource.surf_flags(self.root), drawpaths.KINDS, texinfo)
        return dc.check_flags(refsource.flag_reads(self.root, "SURF_"), covered, roles or {}, "FLAG_ROLES", "kind")


class SurfaceFlagTest(TempTest):
    def test_a_kinds_flag_needs_nothing(self) -> None:
        self.write_sources(a=FUNC % ("f", "SURF_ALPHA | SURF_SKY"))
        assert self.surface() == []

    def test_a_new_flag_read(self) -> None:
        self.write_sources(a=FUNC % ("f", "SURF_NEW"), b=FUNC % ("g", "SURF_NEW"))
        found = self.surface()
        assert len(found) == 1
        assert "SURF_NEW" in found[0]
        assert "a.c f" in found[0]
        assert "b.c g" in found[0]

    def test_a_composite_read_counts_as_its_members(self) -> None:
        self.write_sources(a=FUNC % ("f", "SURF_BOTH"))
        found = self.surface()
        assert len(found) == 1
        assert "SURF_NEW" in found[0]
        assert "SURF_BOTH" not in found[0]

    def test_a_face_flag_needs_a_role(self) -> None:
        self.write_sources(a=FUNC % ("f", "SURF_DRAWSKY"))
        assert "SURF_DRAWSKY" in self.surface()[0]  # its value is the sky kind's, but the renderer sets it itself
        assert self.surface({"SURF_DRAWSKY": drawpaths.FlagRole("internal", "why", "")}) == []

    def test_a_renderer_header_texinfo_flag_by_name(self) -> None:
        self.write_sources(a=FUNC % ("f", "SURF_BAKED"))
        (self.root / "ref_gl/gl_model.h").write_text(MODEL_H + "#define SURF_BAKED 0x20\n")
        assert "SURF_BAKED" in self.surface()[0]  # a kind sets 0x20 (trans66), but the name is not listed
        assert self.surface(texinfo=("SURF_BAKED",)) == []

    def test_a_stale_role(self) -> None:
        self.write_sources(a=FUNC % ("f", "SURF_ALPHA"))
        found = self.surface({"SURF_OLD": drawpaths.FlagRole("internal", "why", "")})
        assert len(found) == 1
        assert "SURF_OLD" in found[0]
        assert "stale" in found[0]


class EntityFlagTest(TempTest):
    def entity(self, roles: dict[str, drawpaths.FlagRole]) -> list[str]:
        reads = refsource.flag_reads(self.root, r"RF2?_")
        return dc.check_flags(reads, {"RF_TRANSLUCENT"}, roles, "ENTITY_FLAG_ROLES", "drawer")

    def test_a_drawn_flag_needs_nothing(self) -> None:
        self.write_sources(a=FUNC % ("f", "RF_TRANSLUCENT"))
        assert self.entity({}) == []

    def test_a_new_flag(self) -> None:
        self.write_sources(a=FUNC % ("f", "RF2_NEW"))
        found = self.entity({})
        assert len(found) == 1
        assert "RF2_NEW" in found[0]
        assert self.entity({"RF2_NEW": drawpaths.FlagRole("model", "why", "")}) == []

    def test_a_stale_role(self) -> None:
        self.write_sources(a=FUNC % ("f", "RF_TRANSLUCENT"))
        found = self.entity({"RF_OLD": drawpaths.FlagRole("model", "why", "")})
        assert len(found) == 1
        assert "RF_OLD" in found[0]


class SettingTest(TempTest):
    def setUp(self) -> None:
        super().setUp()
        self.write_sources(a='void f(void)\n{\n\tCvar_Get("r_bloom", "0", 0);\n}\n')

    def settings(self, default: str = "0", **fields: object) -> list[str]:
        st = drawpaths.Setting("drawpaths_x", **fields)  # type: ignore[arg-type]
        rows = {"r_bloom": row("setting", default), "r_gone": row("setting", "0")}
        return dc.check_settings({"x": st}, refsource.cvars(self.root), rows)

    def test_a_default_that_holds(self) -> None:
        toggle = drawpaths.Toggle("world", "r_bloom", "1")
        proof = drawpaths.SettingProof(toggle="r_bloom")
        assert self.settings(toggles=(toggle,), proof=proof) == []

    def test_a_changed_default(self) -> None:
        found = self.settings("1", cvars={"r_bloom": "0"}, proof=drawpaths.SettingProof(logs=("a",)))
        assert len(found) == 1
        assert "review the draw-path map's setting x" in found[0]

    def test_a_removed_cvar(self) -> None:
        found = self.settings(cvars={"r_gone": "1"}, proof=drawpaths.SettingProof(logs=("a",)))
        assert "review the draw-path map's setting x" in found[0]
        assert "gone" in found[0]

    def test_a_setting_without_a_proof(self) -> None:
        found = self.settings(cvars={"r_bloom": "1"})
        assert len(found) == 1
        assert "no proof" in found[0]

    def test_the_baseline_needs_none(self) -> None:
        assert self.settings() == []
        assert self.settings(toggles=(drawpaths.Toggle("world", "r_bloom", "1"),)) == []

    def test_a_toggle_proof_names_a_toggle(self) -> None:
        found = self.settings(cvars={"r_bloom": "1"}, proof=drawpaths.SettingProof(toggle="r_bloom"))
        assert any("proof.toggle" in f for f in found)

    def test_a_value_that_changes_nothing(self) -> None:
        found = self.settings(cvars={"r_bloom": "0"}, proof=drawpaths.SettingProof(logs=("a",)))
        assert found == [
            "review the draw-path map's setting x: cvar r_bloom at '0' changes nothing (" + dc.MAP_FILE + ")"
        ]
        toggle = drawpaths.Toggle("world", "r_bloom", "0")  # back to the default from the setting's 1: a change
        assert (
            self.settings(cvars={"r_bloom": "1"}, toggles=(toggle,), proof=drawpaths.SettingProof(toggle="r_bloom"))
            == []
        )

    def test_a_set_cvar_has_the_role_setting(self) -> None:
        rows = {"r_bloom": row("picture", "0")}
        st = drawpaths.Setting("drawpaths_x", {"r_bloom": "1"}, proof=drawpaths.SettingProof(logs=("a",)))
        assert "make it setting" in dc.check_settings({"x": st}, refsource.cvars(self.root), rows)[0]

    def test_another_map_needs_a_proof(self) -> None:
        assert "no proof" in self.settings(map="gen_other")[0]


class SceneTest(unittest.TestCase):
    def declared(self, setting: str) -> SceneSpec:
        shots = drawpaths.plan(setting)
        differ, same = drawpaths.assertions(shots)
        counts, logs = drawpaths.proof(setting, shots)
        return spec(drawpaths.SETTINGS[setting].scene, differ=differ, same=same, counts=counts, logs=logs)

    def check(self, specs: list[SceneSpec]) -> list[str]:
        settings = {"bloom": drawpaths.SETTINGS["bloom"]}
        return dc.check_scenes({s.name: s for s in specs}, settings, {})

    def test_a_scene_that_declares_all(self) -> None:
        assert self.check([self.declared("bloom"), spec(dc.SWITCHES)]) == []

    def test_a_missing_scene(self) -> None:
        found = self.check([spec(dc.SWITCHES)])
        assert found == [f for f in found if "scene drawpaths_bloom is missing" in f]
        assert len(found) == 1

    def test_a_missing_assertion(self) -> None:
        s = self.declared("bloom")
        short = spec(s.name, differ=list(s.differ)[1:], same=s.same)
        found = self.check([short, spec(dc.SWITCHES)])
        assert len(found) == 1
        assert "differ: 1 missing" in found[0]

    def test_an_added_assertion(self) -> None:
        s = self.declared("bloom")
        more = spec(s.name, differ=s.differ, same=[*s.same, (1, 2, (0, 12, 32, 44))])
        found = self.check([more, spec(dc.SWITCHES)])
        assert len(found) == 1
        assert "same: 1 added" in found[0]

    def test_a_repeated_assertion_counts(self) -> None:
        s = self.declared("bloom")
        twice = spec(s.name, differ=[*s.differ, s.differ[0]], same=s.same)
        assert "differ: 1 added" in self.check([twice, spec(dc.SWITCHES)])[0]

    def test_counts_and_logs_are_held(self) -> None:
        s = self.declared("bloom")
        wrong = spec(s.name, differ=s.differ, same=s.same, counts={1: {"x": 1}}, logs=["a"])
        found = self.check([wrong, spec(dc.SWITCHES)])
        assert len(found) == 2  # noqa: PLR2004

    def test_a_scene_of_no_setting(self) -> None:
        found = self.check([self.declared("bloom"), spec(dc.SWITCHES), spec("drawpaths_stray")])
        assert len(found) == 1
        assert "drawpaths_stray" in found[0]

    def test_the_switches_scene(self) -> None:
        added = spec(dc.SWITCHES, same=[(1, 2)])
        found = self.check([self.declared("bloom"), added])
        assert len(found) == 1
        assert dc.SWITCHES in found[0]


class ReferenceTest(TempTest):
    def refs(self, also: dict[str, tuple[str, str]], roles: dict[str, drawpaths.FlagRole]) -> list[str]:
        tables = {"FLAG_ROLES": roles, "ENTITY_FLAG_ROLES": {}}
        return dc.check_references(self.root, {"view_a", "drawpaths_x"}, also, tables)

    def test_an_also_scene_gone(self) -> None:
        (self.root / "tests/host").mkdir(parents=True)
        (self.root / "tests/host/clscenes.py").write_text("@scene\ndef entity_effects() -> Scene:\n    pass\n")
        host, replay = "tests/host/clscenes.py", "tests/replay/scenes"
        assert self.refs({"a": (host, "entity_effects"), "b": (replay, "view_a")}, {}) == []
        found = self.refs({"a": (host, "entity_gone"), "b": (replay, "view_gone")}, {})
        assert len(found) == 2  # noqa: PLR2004
        assert "entity_gone" in found[0]
        assert "view_gone" in found[1]

    def test_a_role_scene(self) -> None:
        roles = {
            "SURF_A": drawpaths.FlagRole("internal", "why", "view_a"),
            "SURF_B": drawpaths.FlagRole("internal", "why", "view_gone"),
        }
        found = self.refs(
            {},
            roles
            | {
                "SURF_C": drawpaths.FlagRole("internal", "why", ""),
                "SURF_D": drawpaths.FlagRole("internal", "why", "drawpaths_x"),
            },
        )
        assert len(found) == 1
        assert "view_gone" in found[0]


class PickTest(TempTest):
    SITE = ("a.c", "f")

    def picks(self, listed: dict[tuple[str, str], str]) -> list[str]:
        return dc.check_picks(refsource.picture_picks(self.root), listed)

    def test_a_texinfo_read(self) -> None:
        self.write_sources(a="void f(void)\n{\n\timage = surf->texinfo->image;\n}\n")
        found = self.picks({})
        expected = (
            "a face's picture is taken without the animation in a.c f; add it to PICTURE_PICKS with the reason, "
            f"or draw through R_TextureAnimation ({dc.MAP_FILE})"
        )
        assert found == [expected]
        assert self.picks({self.SITE: "why"}) == []

    def test_a_declared_texinfo_pointer(self) -> None:
        self.write_sources(a="void f(void)\n{\n\tmtexinfo_t *x;\n\timage = x->image;\n}\n")
        assert len(self.picks({})) == 1

    def test_a_write_is_not_a_read(self) -> None:
        self.write_sources(a="void f(void)\n{\n\tmtexinfo_t *x;\n\tx->image = other;\n}\n")
        assert self.picks({}) == []

    def test_a_stale_pick(self) -> None:
        self.write_sources(a="void f(void)\n{\n}\n")
        found = self.picks({self.SITE: "why"})
        assert len(found) == 1
        assert "stale" in found[0]
        assert "a.c f" in found[0]


class CvarTest(TempTest):
    GET = 'void f(void)\n{\n\tCvar_Get("%s", "%s", 0);\n}\n'

    def cvars(self, rows: dict[str, drawcvars.CvarRow], specs: dict[str, SceneSpec] | None = None) -> list[str]:
        settings = {"s": drawpaths.Setting("drawpaths_s", {"r_set": "0"})}
        return dc.check_cvars(refsource.cvars(self.root), rows, settings, specs or {})

    def test_a_cvar_with_its_row(self) -> None:
        self.write_sources(a=self.GET % ("r_a", "1"))
        assert self.cvars({"r_a": row("output")}) == []

    def test_a_new_cvar(self) -> None:
        self.write_sources(a=self.GET % ("r_a", "1"))
        found = self.cvars({})
        assert len(found) == 1
        assert "r_a" in found[0]
        assert "drawcvars.py" in found[0]

    def test_conflicting_defaults(self) -> None:
        self.write_sources(a=self.GET % ("r_a", "1"), b=self.GET % ("r_a", "2"))
        found = self.cvars({"r_a": row("output")})
        assert len(found) == 1
        assert "different defaults" in found[0]

    def test_a_changed_default(self) -> None:
        self.write_sources(a=self.GET % ("r_a", "2"))
        assert "default" in self.cvars({"r_a": row("output", "1")})[0]

    def test_a_stale_row(self) -> None:
        self.write_sources(a=self.GET % ("r_a", "1"))
        found = self.cvars({"r_a": row("output"), "r_old": row("engine")})
        assert len(found) == 1
        assert "r_old" in found[0]
        assert "stale" in found[0]

    def test_a_picture_needs_a_proof(self) -> None:
        self.write_sources(a=self.GET % ("r_a", "1"))
        assert "no proof" in self.cvars({"r_a": row("picture")})[0]
        shot: drawcvars.CvarProof = drawpaths.SwitchShot("0", "world", None, "")
        assert self.cvars({"r_a": row("picture", proof=shot)}) == []

    def test_a_picture_scene_proof(self) -> None:
        self.write_sources(a=self.GET % ("r_a", "1"))
        rows = {"r_a": row("picture", proof=drawcvars.SceneProof("drawpaths_s"))}
        assert "missing" in self.cvars(rows)[0]
        assert "no differ pair" in self.cvars(rows, {"drawpaths_s": spec("drawpaths_s")})[0]
        assert "does not set it" in self.cvars(rows, {"drawpaths_s": spec("drawpaths_s", differ=[(1, 2)])})[0]
        named = spec("view_x", differ=[(1, 2)], build=lambda s: s.cvar("r_a", "0"))
        assert self.cvars({"r_a": row("picture", proof=drawcvars.SceneProof("view_x"))}, {"view_x": named}) == []

    def test_the_registration_forms(self) -> None:
        self.write_sources(
            a='static const struct { cvar_t **var; } r_cvars[] =\n{\n\t{ &r_a,\t"r_a",\t"1",\t0 },\n};\n',
            b='void f(void)\n{\n\tx = ri.Cvar_Get ( "r_b" , "2", 0 );\n}\n',
        )
        found = refsource.cvars(self.root)
        assert [(r.name, r.default) for r in [*found["r_a"], *found["r_b"]]] == [("r_a", "1"), ("r_b", "2")]

    def test_a_setting_needs_a_settings_row(self) -> None:
        self.write_sources(a=self.GET % ("r_set", "1"), b=self.GET % ("r_other", "1"))
        assert self.cvars({"r_set": row("setting"), "r_other": row("output")}) == []
        found = self.cvars({"r_set": row("setting"), "r_other": row("setting")})
        assert len(found) == 1
        assert "r_other" in found[0]


class IssueTest(unittest.TestCase):
    def test_a_filed_mark(self) -> None:
        rows = {"r_a": row("picture", proof=drawpaths.SwitchShot("0", "world", None, "#123"))}
        known = [drawpaths.Known("#5", ("lightmapped",), ("chain",))]
        assert dc.check_issues(rows, known, {"view_a": spec("view_a", group="view", differ=[(1, 2, None, "#7")])}) == []

    def test_an_unfiled_mark(self) -> None:
        rows = {"r_a": row("picture", proof=drawpaths.SwitchShot("0", "world", None, drawpaths.UNFILED))}
        found = dc.check_issues(rows, [drawpaths.Known(drawpaths.UNFILED, ("lightmapped",), ("chain",))], {})
        assert len(found) == 2  # noqa: PLR2004
        assert found[0].startswith("issue mark not filed: ")
        assert "r_a" in found[0]
        assert "KNOWN row 0" in found[1]

    def test_an_unfiled_mark_in_a_scene(self) -> None:
        mark = [(1, 2, None, drawpaths.UNFILED)]
        found = dc.check_issues({}, [], {"view_a": spec("view_a", group="view", differ=mark)})
        assert len(found) == 1
        assert "view_a" in found[0]
        assert (
            dc.check_issues({}, [], {"drawpaths_a": spec("drawpaths_a", differ=mark)}) == []
        )  # a drawpaths scene's marks come from KNOWN and the cvar rows, which are checked there

    def test_a_malformed_mark(self) -> None:
        specs = {"view_a": spec("view_a", group="view", differ=[(1, 2, None, "12")])}
        assert "not #<number>" in dc.check_issues({}, [], specs)[0]


class RunTest(unittest.TestCase):
    def shot(self, tiles: str) -> run.Shot:
        return run.Shot("64x64", tiles, tiles)

    def test_whole_tiles_count_rows_from_the_bottom(self) -> None:
        assert run.whole_tiles("640x480", (0, 0, 32, 32)) == [14 * 20]  # the top left tile: the top row's first
        assert run.whole_tiles("640x480", (0, 448, 64, 480)) == [0, 1]
        assert run.whole_tiles("100x50", None) == [0, 1, 2]  # partial tiles left out

    def test_a_region_without_a_whole_tile(self) -> None:
        with self.assertRaises(ValueError):
            run.whole_tiles("640x480", (10, 10, 40, 40))

    def check(self, **fields: object) -> str:
        shots = run.Hashes(shots={1: self.shot("aaaabbbbccccdddd"), 2: self.shot("aaaabbbbcccceeee")})
        return run.check_shots(spec("s", **fields), shots)

    def test_differ_and_same(self) -> None:
        assert self.check(differ=[(1, 2)], same=[(1, 2, (0, 32, 64, 64))]) == ""  # the top row is equal
        assert "expects them to differ" in self.check(differ=[(1, 2, (0, 32, 64, 64))])
        assert "expects them equal" in self.check(same=[(1, 2)])

    def test_a_known_failure(self) -> None:
        assert self.check(differ=[(1, 2, (0, 32, 64, 64), "#7")]) == ""
        assert "fixed: remove the issue mark #7" in self.check(differ=[(1, 2, None, "#7")])


class MapTest(unittest.TestCase):
    def test_every_cell_is_asserted_or_has_its_reason(self) -> None:
        cells = drawpaths.cells()
        assert cells
        for c in cells:
            assert c.status in ("asserted", "known", "drawn", "n/a"), c
            if c.status != "asserted":
                assert c.reason, c

    def test_every_setting_drawer_and_subject_has_a_cell(self) -> None:
        cells = drawpaths.cells()
        for name, setting in drawpaths.SETTINGS.items():
            for drawer, d in drawpaths.DRAWERS.items():
                mine = [c for c in cells if c.setting == name and c.drawer == drawer]
                assert mine, (name, drawer)
                if drawer not in setting.drawers:
                    continue
                subjects = drawpaths.ALIAS_MODELS if drawpaths.VIEWS[d.view].surface == "alias" else drawpaths.KINDS
                assert {c.subject for c in mine} >= set(subjects), (name, drawer)
                lit = drawer in ("world", "entity") and not setting.no_dlights  # the drawers with a dynamic-light shot
                assert any("dlight" in c.change for c in mine) or not lit, (name, drawer)

    def test_the_table_has_every_cell(self) -> None:
        text = dc.table()
        section = text.split("## Cells")[1].split("## ")[0]
        assert section.count("\n| ") - 2 == len(drawpaths.cells())


if __name__ == "__main__":
    unittest.main()
