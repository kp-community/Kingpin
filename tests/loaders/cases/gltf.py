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
"""gltf.py: glTF replacement models on the renderer's loader: the container and
its buffers, the loader's own checks and the `extras.kingpin` keys, static meshes, morph targets and emitters, skinned
meshes with their clips and frame mapping, and the model-level lookup and fallback. A case is a .glb or .gltf made by
formats/gltf.py and the original model beside it; the loader is RM_LoadGltf as Mod_LoadAliasModelEx calls it (a sizing
pass, then the real one), or the whole model registration. Where the code does something the kp-docs pages do not say,
the case says what the code does."""

import base64
import hashlib
import json
import re
from collections.abc import Callable, Iterator, Mapping, Sequence
from typing import Any

from loaders.cases import Case, Expect, Ok, Refuse
from loaders.formats import alias, gltf
from loaders.formats.alias import Sfxdef, Sfxentry
from loaders.formats.gltf import Glb


def refuse(msg: str) -> Refuse:
    """the loader refuses with this text (after the model's name and a colon)"""
    return Refuse(re.escape(msg))


def qpos(p: Sequence[float]) -> str:
    """a glTF position as the loader keeps it, in Quake axes: (x, y, z) becomes (x, -z, y)"""
    return ":".join(f"{v:g}" for v in (p[0], -p[2], p[1]))


STATIC = {
    "numframes": "1",
    "numposeverts": "3",
    "numverts": "3",
    "numindexes": "3",
    "numtris": "1",
    "nummeshes": "1",
    "indexes": "0,2,1",
    "badnormals": "0",
    "skeletal": "0",
}


def built(**over: str) -> Ok:
    """what a good load of the triangle reports (plus these changes)"""
    return Ok({**STATIC, **over})


def slug(name: str) -> str:
    """a file name for a case that is the same on every run (a model's name is part of what the loader sees)"""
    return "g_" + hashlib.md5(name.encode(), usedforsecurity=False).hexdigest()[:10]


def model_name(name: str, *, mdx: bool = False) -> str:
    return f"models/gen/{slug(name)}.{'mdx' if mdx else 'md2'}"


def case(
    name: str,
    part: str,
    doc: str,
    glb: "Glb | bytes | Callable[[str], Glb | bytes]",
    want: Expect,
    *,
    orig: alias.Alias | None = None,
    ext: str = "glb",
    extras: Mapping[str, bytes] | None = None,
    files: Mapping[str, bytes] | None = None,
    verbose: int = 1,
    loader: str = "gltf",
    args: Mapping[str, str] | None = None,
) -> Case:
    """a glTF file, the original beside it, and what RM_LoadGltf does (the whole file is the case's file). glb may be a
    function of the original's game path (for a key that names the model)"""
    model = orig or alias.minimal()
    made = glb(model_name(name, mdx=model.mdx)) if callable(glb) else glb
    data = made if isinstance(made, bytes) else made.glb()
    both = {("mdx" if model.mdx else "md2"): model.build(), **(extras or {})}
    return Case(
        name,
        part,
        doc,
        data,
        want,
        "n/a",
        loader=loader,
        folder="models/gen",
        ext=ext,
        path=f"models/gen/{slug(name)}.{ext}",
        extras=both,
        files={k.replace("@", slug(name)): v for k, v in (files or {}).items()},
        args={"orig": "mdx" if model.mdx else "md2", "verbose": str(verbose), **(args or {})},
    )


def tri(**kw: Any) -> Glb:  # noqa: ANN401
    return gltf.triangle(**kw)


def with_doc(g: Glb, **edits: Any) -> Glb:  # noqa: ANN401
    """the builder with top-level keys of the document set"""
    g.doc.update(edits)
    return g


# ---- the container ----


def container_cases() -> Iterator[Case]:  # noqa: PLR0915
    good = tri().glb()
    yield case(
        "gltf.file.valid",
        "GLTF-S09",
        "the triangle: the plain good load",
        good,
        built(pos0=";".join(qpos(p) for p in gltf.POSITIONS)),
    )
    for n in (0, 1, 19):
        yield case(
            f"gltf.file.length_{n}",
            "GLTF-C02",
            f"the first {n} bytes of a file",
            good[:n],
            refuse("file size %i not acceptable".replace("%i", str(n))),
        )
    yield case(
        "gltf.file.length_20_bad_magic",
        "GLTF-C02",
        "20 bytes that are not a glTF: parsed as JSON",
        bytes(20),
        refuse("glTF parse: invalid JSON"),
    )
    yield case(
        "gltf.file.magic_damaged",
        "GLTF-C03",
        "a GLB whose magic is damaged is parsed as JSON",
        b"glTX" + good[4:],
        refuse("glTF parse: invalid JSON"),
    )
    for v in (0, 1):
        yield case(
            f"gltf.glb.version_{v}",
            "GLTF-C04",
            f"a GLB of version {v}",
            good[:4] + v.to_bytes(4, "little") + good[8:],
            refuse("glTF parse: glTF 1.0 (not supported)"),
        )
    for v in (3, 100):
        yield case(
            f"gltf.glb.version_{v}",
            "GLTF-C04",
            f"a GLB of version {v}",
            good[:4] + v.to_bytes(4, "little") + good[8:],
            refuse("glTF parse: not a glTF binary (or an unsupported buffer)"),
        )
    yield case(
        "gltf.glb.length_field_over",
        "GLTF-C05",
        "a total length that is more than the file",
        good[:8] + (len(good) + 1).to_bytes(4, "little") + good[12:],
        refuse("glTF parse: file too short or truncated"),
    )
    yield case(
        "gltf.glb.length_field_under",
        "GLTF-C05",
        "a total length that is less than the file: accepted",
        good[:8] + (20).to_bytes(4, "little") + good[12:],
        built(),
    )
    yield case(
        "gltf.glb.json_chunk_too_long",
        "GLTF-C06",
        "a JSON chunk longer than the file",
        good[:12] + (len(good)).to_bytes(4, "little") + good[16:],
        refuse("glTF parse: file too short or truncated"),
    )
    yield case(
        "gltf.glb.json_chunk_type",
        "GLTF-C06",
        "a first chunk that is not JSON",
        good[:16] + b"XXXX" + good[20:],
        refuse("glTF parse: not a glTF binary (or an unsupported buffer)"),
    )
    yield case(
        "gltf.glb.json_chunk_empty",
        "GLTF-C06",
        "a JSON chunk of length 0",
        gltf.container(b"", None),
        refuse("glTF parse: invalid JSON"),
    )
    j = len(json.dumps(tri().finish(), separators=(",", ":")).encode())
    pad = j + (-j % 4)
    bin_at = 20 + pad
    yield case(
        "gltf.glb.bin_chunk_too_long",
        "GLTF-C07",
        "a BIN chunk longer than the file",
        good[:bin_at] + (len(good)).to_bytes(4, "little") + good[bin_at + 4 :],
        refuse("glTF parse: file too short or truncated"),
    )
    yield case(
        "gltf.glb.bin_chunk_type",
        "GLTF-C07",
        "a second chunk that is not BIN",
        good[: bin_at + 4] + b"XXXX" + good[bin_at + 8 :],
        refuse("glTF parse: not a glTF binary (or an unsupported buffer)"),
    )
    yield case(
        "gltf.glb.junk_after_json",
        "GLTF-C07",
        "8 bytes of padding after the JSON chunk and no BIN chunk",
        gltf.container(json.dumps(tri().finish(), separators=(",", ":")).encode() + b" " * 0, bytes(8)),
        refuse("glTF"),
    )
    yield case(
        "gltf.glb.chunk_after_bin", "GLTF-C07", "a third chunk after BIN is never read", good + bytes(12), built()
    )
    yield case(
        "gltf.glb.no_bin_chunk",
        "GLTF-C10",
        "a GLB with no BIN chunk whose accessors need one",
        gltf.container(json.dumps(tri().finish(), separators=(",", ":")).encode()),
        refuse("out of memory or unreadable vertex data"),
    )
    yield case(
        "gltf.glb.json_not_json",
        "GLTF-C08",
        "a JSON chunk that is not JSON",
        gltf.container(b"{not json"),
        refuse("glTF parse: invalid JSON"),
    )
    d = tri().finish()
    d["asset"]["version"] = "1.0"
    yield case("gltf.glb.asset_version_1", "GLTF-C08", "asset.version 1.0", tri().glb(doc=d), refuse("glTF 1.0"))
    d = tri().finish()
    d["asset"]["version"] = "3.0"
    yield case("gltf.glb.asset_version_3", "GLTF-C08", "asset.version 3.0 is not checked", tri().glb(doc=d), built())
    d = tri().finish()
    del d["meshes"][0]["primitives"][0]["attributes"]
    yield case(
        "gltf.glb.required_missing",
        "GLTF-C08",
        "a primitive with no attributes",
        tri().glb(doc=d),
        refuse("glTF validation: invalid glTF"),
    )
    d = tri().finish()
    d["buffers"][0]["byteLength"] += 1000
    yield case(
        "gltf.glb.buffer_longer_than_bin",
        "GLTF-C10",
        "a buffer longer than the BIN chunk",
        tri().glb(doc=d),
        refuse("glTF buffers: file too short or truncated"),
    )
    # accessors, views
    g = tri()
    g.doc["accessors"][0]["count"] = 0
    yield case(
        "gltf.accessor.count_zero", "GLTF-C20", "an accessor of count 0", g, refuse("glTF validation: invalid glTF")
    )
    g = tri()
    g.doc["accessors"][0]["componentType"] = 5124
    yield case("gltf.accessor.component_type", "GLTF-C20", "component type 5124", g, refuse("glTF"))
    g = tri()
    g.doc["accessors"][0]["count"] = 4
    yield case(
        "gltf.accessor.past_view",
        "GLTF-C21",
        "an accessor one element past its view",
        g,
        refuse("glTF validation: file too short or truncated"),
    )
    g = tri()
    g.doc["bufferViews"][0]["byteLength"] += 4096
    yield case(
        "gltf.view.past_buffer",
        "GLTF-C22",
        "a view past its buffer",
        g,
        refuse("glTF validation: file too short or truncated"),
    )
    g = tri()
    g.doc["accessors"].append({"componentType": gltf.UBYTE, "count": 16777217, "type": "SCALAR"})
    yield case(
        "gltf.accessor.elements_16m_plus_1",
        "GLTF-C23",
        "an accessor of 16777217 elements (no data)",
        g,
        refuse("accessor 4 has more than 16777216 elements"),
    )
    g = tri()
    g.doc["accessors"].append({"componentType": gltf.UBYTE, "count": 16777216, "type": "SCALAR"})
    yield case(
        "gltf.accessor.elements_16m", "GLTF-C23", "an accessor of 16777216 elements (no data): allowed", g, built()
    )
    g = tri()
    g.doc["bufferViews"][3]["byteStride"] = 8
    yield case(
        "gltf.accessor.index_stride",
        "GLTF-C24",
        "an index accessor in a view with a byte stride",
        g,
        refuse("glTF validation: file too short or truncated"),
    )
    g = tri()
    g.doc["accessors"][0]["sparse"] = {
        "count": 5,
        "indices": {"bufferView": 3, "componentType": gltf.USHORT},
        "values": {"bufferView": 0},
    }
    yield case(
        "gltf.accessor.sparse_count_over",
        "GLTF-C25",
        "a sparse accessor that replaces more values than it has",
        g,
        refuse("glTF validation: file too short or truncated"),
    )
    g = tri()
    g.doc["accessors"][0]["sparse"] = {
        "count": 0,
        "indices": {"bufferView": 3, "componentType": gltf.USHORT},
        "values": {"bufferView": 0},
    }
    yield case(
        "gltf.accessor.sparse_count_zero",
        "GLTF-C25",
        "a sparse accessor of count 0",
        g,
        refuse("glTF validation: invalid glTF"),
    )
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["indices"] = g.accessor([0, 1, 3], gltf.USHORT, "SCALAR")
    yield case(
        "gltf.index.past_vertices",
        "GLTF-C28",
        "an index of 3 in a mesh of 3 vertices",
        g,
        refuse("glTF validation: file too short or truncated"),
    )
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["indices"] = g.accessor([0, 1], gltf.USHORT, "SCALAR")
    yield case("gltf.index.two_only", "GLTF-S07", "two indices: no triangle", g, refuse("no triangles"))
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["indices"] = g.accessor([0, 1, 2, 0], gltf.USHORT, "SCALAR")
    yield case("gltf.index.four_loses_one", "GLTF-S07", "four indices: the fourth is dropped silently", g, built())
    for comp, label in ((gltf.UBYTE, "u8"), (gltf.UINT, "u32")):
        g = tri()
        g.doc["meshes"][0]["primitives"][0]["indices"] = g.accessor([0, 1, 2], comp, "SCALAR")
        yield case(f"gltf.index.type_{label}", "GLTF-S07", f"indices as {label}", g, built())
    g = tri(indices=False)
    yield case("gltf.index.none", "GLTF-S07", "no indices: 0, 1, 2", g, built())
    # extensions
    g = tri()
    g.doc["extensionsRequired"] = ["KHR_materials_clearcoat"]
    yield case(
        "gltf.ext.required_unknown",
        "GLTF-C30",
        "a required extension that is not supported",
        g,
        refuse("required extension KHR_materials_clearcoat is not supported"),
    )
    for label, ext in (
        ("texture_transform", "KHR_texture_transform"),
        ("emissive_strength", "KHR_materials_emissive_strength"),
    ):
        g = tri()
        g.doc["extensionsRequired"] = [ext]
        g.doc["extensionsUsed"] = [ext]
        yield case(f"gltf.ext.required_{label}", "GLTF-C30", f"{ext} required", g, built())
    g = tri()
    g.doc["extensionsRequired"] = ["khr_texture_transform"]
    yield case(
        "gltf.ext.required_case",
        "GLTF-C30",
        "a lower-case spelling of a supported name",
        g,
        refuse("required extension khr_texture_transform is not supported"),
    )
    g = tri()
    g.doc["extensionsUsed"] = ["KHR_materials_clearcoat"]
    yield case(
        "gltf.ext.used_unknown",
        "GLTF-C31",
        "a used extension that is not supported: said once, the file loads",
        g,
        Ok({**STATIC, "diag": "re:^3:extension KHR_materials_clearcoat"}),
    )
    g = tri()
    g.doc["bufferViews"][0]["extensions"] = {
        "EXT_meshopt_compression": {
            "buffer": 0,
            "byteOffset": 0,
            "byteLength": 36,
            "byteStride": 12,
            "count": 3,
            "mode": "ATTRIBUTES",
        }
    }
    g.doc["extensionsUsed"] = ["EXT_meshopt_compression"]
    yield case(
        "gltf.ext.meshopt",
        "GLTF-C29",
        "a buffer view with meshopt compression",
        g,
        refuse("meshopt compression is not supported"),
    )


# ---- buffers and paths (.gltf with a .bin, data: URIs) ----


def text_form(g: Glb, name: str, uri: str | None = None) -> tuple[bytes, dict[str, bytes]]:
    """the .gltf JSON of g (its buffer named uri, or the case's own .bin) and the files that go with it"""
    s = slug(name)
    data, blob = g.gltf(uri if uri is not None else f"{s}.bin")
    return data, {f"models/gen/{s}.bin": blob}


def external_cases() -> Iterator[Case]:
    name = "gltf.buffer.external_ok"
    data, files = text_form(tri(), name)
    yield case(name, "GLTF-C11", "a .gltf with its .bin beside it", data, built(), ext="gltf", files=files)
    name = "gltf.buffer.missing"
    data, _ = text_form(tri(), name)
    yield case(
        name,
        "GLTF-C11",
        "the .bin is not there",
        data,
        Refuse(r"glTF buffers: models/gen/g_\w+\.bin not found"),
        ext="gltf",
    )
    name = "gltf.buffer.short"
    data, files = text_form(tri(), name)
    yield case(
        name,
        "GLTF-C11",
        "a .bin of 4 bytes for a buffer of more",
        data,
        Refuse(r"glTF buffers: models/gen/g_\w+\.bin is 4 bytes, the buffer says \d+"),
        ext="gltf",
        files={k: v[:4] for k, v in files.items()},
    )
    name = "gltf.buffer.longer_ok"
    data, files = text_form(tri(), name)
    yield case(
        name,
        "GLTF-C11",
        "a .bin longer than its buffer",
        data,
        built(),
        ext="gltf",
        files={k: v + bytes(64) for k, v in files.items()},
    )
    for label, uri, msg in (
        ("drive", "C:/x.bin", "only relative paths with '/' are allowed"),
        ("colon", "a:b.bin", "only relative paths with '/' are allowed"),
        ("backslash", "a\\b.bin", "only relative paths with '/' are allowed"),
        ("percent_backslash", "a%5cb.bin", "only relative paths with '/' are allowed"),
        ("percent_colon", "a%3ab.bin", "only relative paths with '/' are allowed"),
        ("escape", "../../../x.bin", "leaves the game directory"),
        ("escape_percent", "..%2f..%2f..%2fx.bin", "leaves the game directory"),
        ("to_root", "../../x.bin", "x.bin not found"),
        ("leading_slash", "/x.bin", "models/gen/x.bin not found"),
        ("dot_segments", "./a/./../x.bin", "models/gen/x.bin not found"),
        ("literal_percent", "%252e%252e/x.bin", "not found"),
    ):
        name = f"gltf.path.{label}"
        data, _ = text_form(tri(), name, uri)
        yield case(
            name,
            "GLTF-C14" if "x.bin" not in uri or "escape" not in label else "GLTF-C15",
            f"a buffer at {uri!r}",
            data,
            Refuse("glTF buffers: .*" + re.escape(msg)),
            ext="gltf",
        )
    name = "gltf.path.scheme"
    data, _ = text_form(tri(), name, "http://x/y.bin")
    yield case(
        name,
        "GLTF-C13",
        "a buffer URI with a scheme: the message names nothing",
        data,
        refuse("glTF buffers: not a glTF binary (or an unsupported buffer)"),
        ext="gltf",
    )
    name = "gltf.path.too_long_joined"
    data, _ = text_form(tri(), name, "a/" * 60 + "x.bin")
    yield case(
        name,
        "GLTF-C18",
        "a joined path of 128 characters and over",
        data,
        Refuse(r"glTF buffers: the path .* is too long"),
        ext="gltf",
    )
    name = "gltf.path.too_long_result"
    data, _ = text_form(tri(), name, "d" * 60 + ".bin")
    yield case(
        name,
        "GLTF-C18",
        "a normalised path of 64 characters and over",
        data,
        Refuse(r"glTF buffers: .*the path is too long"),
        ext="gltf",
    )
    name = "gltf.path.many_segments"
    data, _ = text_form(tri(), name, "/".join("a" for _ in range(66)) + "/x")
    yield case(name, "GLTF-C18", "over 64 segments: no message of its own", data, Refuse(r"glTF buffers: "), ext="gltf")
    g = tri()
    doc = g.finish()
    b64 = base64.b64encode(bytes(g.blob)).decode()
    doc["buffers"] = [{"byteLength": len(g.blob), "uri": "data:application/octet-stream;base64," + b64}]
    yield case(
        "gltf.buffer.data_uri",
        "GLTF-C12",
        "a buffer in a base64 data: URI",
        json.dumps(doc).encode(),
        built(),
        ext="gltf",
    )
    doc["buffers"] = [{"byteLength": len(g.blob), "uri": "data:application/octet-stream," + b64}]
    yield case(
        "gltf.buffer.data_uri_not_base64",
        "GLTF-C12",
        "a data: URI with no ;base64",
        json.dumps(doc).encode(),
        refuse("glTF buffers: not a glTF binary (or an unsupported buffer)"),
        ext="gltf",
    )
    doc["buffers"] = [{"byteLength": len(g.blob), "uri": "data:application/octet-stream;base64,!!!!"}]
    yield case(
        "gltf.buffer.data_uri_bad_base64",
        "GLTF-C12",
        "bad base64",
        json.dumps(doc).encode(),
        refuse("glTF buffers: external file refused"),
        ext="gltf",
    )
    doc["buffers"] = [{"byteLength": len(g.blob), "uri": "data:application/octet-stream;base64," + b64[:20]}]
    yield case(
        "gltf.buffer.data_uri_short",
        "GLTF-C12",
        "too few base64 characters",
        json.dumps(doc).encode(),
        refuse("glTF buffers: external file refused"),
        ext="gltf",
    )


# ---- the loader's own checks ----


def check_cases() -> Iterator[Case]:  # noqa: C901, PLR0915
    # which nodes are drawn
    g = tri()
    del g.doc["nodes"][0]["mesh"]
    yield case("gltf.nodes.no_mesh", "GLTF-C32", "no node has a mesh", g, refuse("no mesh in the file"))
    yield case(
        "gltf.nodes.draw_false",
        "GLTF-C32",
        "the only mesh node is not drawn",
        tri(extras={"kingpin": {"draw": False}}),
        refuse("no mesh in the file"),
    )
    yield case(
        "gltf.nodes.draw_bad",
        "GLTF-C38",
        "draw is not a boolean",
        tri(extras={"kingpin": {"draw": "no"}}),
        refuse("node 'tri': extras.kingpin.draw must be true or false"),
    )
    yield case(
        "gltf.nodes.model_other",
        "GLTF-C32",
        "every mesh node is for another model",
        tri(extras={"kingpin": {"model": "models/gen/other.md2"}}),
        refuse(
            "no mesh node for this model: the file's mesh nodes are for models/gen/other.md2 (extras.kingpin.model)"
        ),
    )
    nm = "gltf.nodes.model_mine"
    yield case(nm, "GLTF-C32", "a node for this model", lambda m: tri(extras={"kingpin": {"model": m}}), built())
    nm = "gltf.nodes.model_mine_upper"
    yield case(
        nm,
        "GLTF-C32",
        "the model name matched without regard to case",
        lambda m: tri(extras={"kingpin": {"model": m.upper()}}),
        built(),
    )
    g = tri()
    g.doc["nodes"][0]["extras"] = {"kingpin": {"model": "models/gen/other.md2"}}
    g.add("nodes", {"mesh": 0, "name": "second"})
    yield case(
        "gltf.nodes.unnamed_when_none_match",
        "GLTF-C32",
        "none matches: the nodes that name no model are drawn",
        g,
        built(numverts="3", nummeshes="1"),
    )
    g = tri()
    g.add("nodes", {"mesh": 0, "name": "second"})
    yield case(
        "gltf.nodes.two_drawn",
        "GLTF-S38",
        "two mesh nodes of one mesh: two parts (the vertex sets are shared by accessors)",
        g,
        Ok({"numframes": "1", "numtris": "2", "nummeshes": "1"}),
    )
    yield case(
        "gltf.nodes.model_not_string",
        "GLTF-C39",
        "model is not a string",
        tri(extras={"kingpin": {"model": 5}}),
        refuse("node 'tri': extras.kingpin.model must be a string"),
    )
    yield case(
        "gltf.nodes.outside_scene",
        "GLTF-C32",
        "a node outside every scene is drawn",
        with_doc(tri(), scenes=[{"nodes": []}]),
        built(),
    )
    # preflight limits
    g = tri()
    g.doc["materials"] = [{} for _ in range(64)]
    yield case("gltf.limit.materials_64", "GLTF-C33", "64 materials", g, built())
    g = tri()
    g.doc["materials"] = [{} for _ in range(65)]
    yield case(
        "gltf.limit.materials_65", "GLTF-C33", "65 materials", g, refuse("the file has 65 materials, the limit is 64")
    )
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["indices"] = g.accessor([0, 1, 2], gltf.USHORT, "SCALAR")
    g.doc["accessors"].append({"componentType": gltf.UBYTE, "count": 3000000, "type": "SCALAR"})
    g.doc["meshes"][0]["primitives"][0]["indices"] = len(g.doc["accessors"]) - 1
    yield case(
        "gltf.limit.indices_3000000",
        "GLTF-C33",
        "3000000 indices (an accessor with no data reads as zeros)",
        g,
        Ok({"numframes": "1"}),
    )
    g.doc["accessors"][-1]["count"] = 3000001
    yield case(
        "gltf.limit.indices_3000001", "GLTF-C33", "3000001 indices", g, refuse("too many indices (more than 3000000)")
    )
    # extras: shape, keys, types
    yield case(
        "gltf.extras.not_object",
        "GLTF-C35",
        "extras.kingpin that is not an object",
        tri(extras={"kingpin": 3}),
        refuse("node 'tri': extras.kingpin must be an object"),
    )
    yield case(
        "gltf.extras.unknown_key",
        "GLTF-C35",
        "an unknown key",
        tri(extras={"kingpin": {"colour": 1}}),
        refuse("node 'tri': unknown key extras.kingpin.colour"),
    )
    yield case(
        "gltf.extras.skin",
        "GLTF-C35",
        "the removed skin key",
        tri(extras={"kingpin": {"skin": "x"}}),
        refuse("extras.kingpin.skin does not exist"),
    )
    yield case(
        "gltf.extras.key_case",
        "GLTF-C35",
        "a key in another case",
        tri(extras={"kingpin": {"Model": "x"}}),
        refuse("unknown key extras.kingpin.Model"),
    )
    yield case(
        "gltf.extras.other_object_ignored",
        "GLTF-C34",
        "extras that are not an object are ignored",
        with_doc(tri(), asset={"version": "2.0", "extras": {"kingpin": {"bogus": 1}}}),
        built(),
    )
    g = tri()
    g.doc["meshes"][0]["extras"] = {"kingpin": {"bogus": 1}}
    yield case("gltf.extras.on_mesh_not_checked", "GLTF-C34", "a bad key in a mesh's extras is never read", g, built())
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["extras"] = {"kingpin": {"bogus": 1}}
    yield case(
        "gltf.extras.on_primitive_checked",
        "GLTF-C34",
        "a bad key on a drawn primitive",
        g,
        refuse("primitive 0: unknown key extras.kingpin.bogus"),
    )
    g = tri()
    g.doc["nodes"].append({"name": "unused", "mesh": 1, "extras": {"kingpin": {"draw": False}}})
    g.doc["meshes"].append({"primitives": [{"attributes": {}}], "extras": {"kingpin": {"bogus": 1}}})
    yield case(
        "gltf.extras.undrawn_mesh_not_checked",
        "GLTF-C34",
        "a bad key on the mesh of an undrawn node is never read",
        g,
        refuse("glTF"),
    )
    g = tri()
    g.doc["materials"] = [{"extras": {"kingpin": {"bogus": 1}}}]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.extras.on_material_checked",
        "GLTF-C34",
        "a bad key on a material",
        g,
        refuse("material '(unnamed)': unknown key extras.kingpin.bogus"),
    )
    yield case(
        "gltf.extras.flat_ok",
        "GLTF-C36",
        "a flat key is read, with one deprecation line",
        tri(extras={"kingpin_subobject": 0}),
        Ok({**STATIC, "diag": 're:^2:extras key "kingpin_subobject" is deprecated'}),
    )
    yield case(
        "gltf.extras.flat_skin",
        "GLTF-C36",
        "the removed flat skin key",
        tri(extras={"kingpin_skin": "x"}),
        refuse("extras.kingpin_skin was removed (format version 1)"),
    )
    yield case(
        "gltf.extras.flat_unknown",
        "GLTF-C36",
        "another kingpin_ key",
        tri(extras={"kingpin_colour": 1}),
        refuse("unknown key extras.kingpin_colour"),
    )
    yield case(
        "gltf.extras.flat_morph",
        "GLTF-C36",
        "kingpin_morph has no flat form",
        tri(extras={"kingpin_morph": "frames"}),
        refuse("unknown key extras.kingpin_morph"),
    )
    yield case(
        "gltf.extras.new_wins_over_flat",
        "GLTF-C36",
        "extras.kingpin.X wins over the flat key",
        tri(extras={"kingpin": {"subobject": 0}, "kingpin_subobject": 5}),
        built(),
    )
    for label, value, ok in (
        ("int", 0, True),
        ("float_whole", 1.0, True),
        ("exp", 1e1, True),
        ("fraction", 1.5, False),
        ("string", "1", False),
        ("true", True, False),
        ("null", None, False),
        ("list", [], False),
    ):
        want: Expect = (
            built() if ok else refuse("node 'tri': extras.kingpin.subobject / emitter must be a whole number")
        )
        if label == "exp":
            want = built()
        if label == "float_whole":
            want = built()
        yield case(
            f"gltf.extras.subobject_{label}",
            "GLTF-C37",
            f"subobject = {value!r}",
            tri(extras={"kingpin": {"subobject": value}}),
            want,
        )
    for label, value in (("string", "false"), ("number", 0), ("null", None)):
        yield case(
            f"gltf.extras.winding_{label}",
            "GLTF-C38",
            f"winding_reversed = {value!r}",
            tri(extras={"kingpin": {"winding_reversed": value}}),
            refuse("node 'tri': extras.kingpin.winding_reversed must be true or false"),
        )
    yield case(
        "gltf.extras.winding_false",
        "GLTF-S14",
        "winding_reversed false keeps the file's order",
        tri(extras={"kingpin": {"winding_reversed": False}}),
        built(indexes="0,1,2"),
    )
    yield case(
        "gltf.extras.winding_true",
        "GLTF-S14",
        "winding_reversed true flips as the default does",
        tri(extras={"kingpin": {"winding_reversed": True}}),
        built(indexes="0,2,1"),
    )
    yield case(
        "gltf.extras.frames_not_string",
        "GLTF-C39",
        "frames is not a string",
        tri(extras={"kingpin": {"frames": 1}}),
        refuse("node 'tri': extras.kingpin.frames must be a string"),
    )
    yield case(
        "gltf.extras.morph_bad",
        "GLTF-C39",
        "morph is another word",
        tri(extras={"kingpin": {"morph": "sideways"}}),
        refuse("node 'tri': extras.kingpin.morph must be  frames  or  animation "),
    )
    for label, value, msg in (
        ("number", 3, "shading must be a string,  retail  or  pbr "),
        ("word", "shiny", "shading is  shiny : the values are  retail  and  pbr "),
        ("node", "pbr", "shading belongs on a material"),
    ):
        g = tri(extras={"kingpin": {"shading": value}}) if label == "node" else tri()
        if label != "node":
            g.doc["materials"] = [{"extras": {"kingpin": {"shading": value}}}]
            g.doc["meshes"][0]["primitives"][0]["material"] = 0
        yield case(
            f"gltf.extras.shading_{label}",
            "GLTF-C40",
            f"shading = {value!r}",
            g,
            Refuse("extras.kingpin." + re.escape(msg)),
        )
    g = tri()
    g.doc["materials"] = [{"extras": {"kingpin": {"shading": "retail"}}}]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.extras.shading_retail",
        "GLTF-C40",
        "shading retail on a material",
        g,
        built(nummaterials="1", meshes="0:0:3:1"),
    )
    # sub-objects
    mdx2 = alias.minimal(mdx=True, objects=2)
    yield case(
        "gltf.subobject.missing",
        "GLTF-C44",
        "a part with no number against an original of two objects",
        tri(),
        Refuse(r"the original has 2 sub-objects but 1 part\(s\) of the replacement have no sub-object number"),
        orig=mdx2,
    )
    yield case(
        "gltf.subobject.given_by_node_is_not_read",
        "GLTF-C43",
        "a node's own subobject key is not a primitive's",
        tri(extras={"kingpin": {"subobject": 1}}),
        Refuse(r"the original has 2 sub-objects but 1 part\(s\)"),
        orig=mdx2,
    )
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["extras"] = {"kingpin": {"subobject": 1}}
    yield case(
        "gltf.subobject.prim_extras", "GLTF-C43", "a number on the primitive", g, built(meshes="1:0:3:0"), orig=mdx2
    )
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["extras"] = {"kingpin": {"subobject": 32}}
    yield case(
        "gltf.subobject.range_32",
        "GLTF-C43",
        "a number of 32",
        g,
        refuse("primitive 0: sub-object number 32 is out of range (0 to 31)"),
        orig=mdx2,
    )
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["extras"] = {"kingpin": {"subobject": 31}}
    yield case("gltf.subobject.range_31", "GLTF-C43", "a number of 31", g, built(meshes="31:0:3:0"), orig=mdx2)
    g = tri()
    g.doc["materials"] = [{"name": "arm.sub1"}]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.subobject.material_name",
        "GLTF-C43",
        "a material named arm.sub1",
        g,
        built(meshes="1:0:3:1", nummaterials="1"),
        orig=mdx2,
    )
    g = tri()
    g.doc["materials"] = [{"name": "arm", "extras": {"kingpin": {"subobject": 1}}}]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.subobject.material_extras",
        "GLTF-C43",
        "a number in the material's extras",
        g,
        built(meshes="1:0:3:1", nummaterials="1"),
        orig=mdx2,
    )
    g = tri()
    g.doc["materials"] = [{"name": "arm.sub100000"}]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.subobject.name_over_99999",
        "GLTF-C43",
        "a material name .sub100000 gives no number",
        g,
        Refuse(r"the original has 2 sub-objects but 1 part"),
        orig=mdx2,
    )
    yield case(
        "gltf.subobject.single_object_original",
        "GLTF-C44",
        "an original of one object needs no number",
        tri(),
        built(),
    )

    # texture coordinate sets
    def textured(set_: int, *, uv1: bool = False, other: int | None = None) -> Glb:
        g = tri()
        if uv1:
            g.doc["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_1"] = g.accessor(gltf.UVS, typ="VEC2")
        pbr: dict[str, Any] = {"baseColorTexture": {"index": 0, "texCoord": set_}}
        if other is not None:
            pbr["metallicRoughnessTexture"] = {"index": 0, "texCoord": other}
        g.doc["materials"] = [{"pbrMetallicRoughness": pbr}]
        g.doc["meshes"][0]["primitives"][0]["material"] = 0
        g.doc["textures"] = [{"source": 0}]
        g.doc["images"] = [{"uri": "data:image/png;base64,iVBORw0KGgo=", "mimeType": "image/png"}]
        return g

    yield case(
        "gltf.texcoord.set_0", "GLTF-C45", "a texture on set 0", textured(0), built(nummaterials="1", meshes="0:0:3:1")
    )
    yield case(
        "gltf.texcoord.set_1_present",
        "GLTF-C45",
        "a texture on set 1 and the primitive has it",
        textured(1, uv1=True),
        built(nummaterials="1", meshes="0:0:3:1"),
    )
    yield case(
        "gltf.texcoord.set_1_missing",
        "GLTF-C45",
        "set 1 and the primitive has none",
        textured(1),
        Refuse(r"primitive 0: its material '\(unnamed\)' samples TEXCOORD_1, which the primitive does not have"),
    )
    yield case(
        "gltf.texcoord.set_2",
        "GLTF-C45",
        "set 2",
        textured(2),
        Refuse(
            r"material '\(unnamed\)': base colour uses TEXCOORD_2: only TEXCOORD_0 and TEXCOORD_1 are read|TEXCOORD_2"
        ),
    )
    yield case(
        "gltf.texcoord.mixed",
        "GLTF-C45",
        "two slots on different sets",
        textured(0, uv1=True, other=1),
        Refuse(r"the textures of one material must use one set"),
    )
    # material values
    material_values: list[tuple[str, str, Any, str]] = [
        ("base_over", "pbrMetallicRoughness", {"baseColorFactor": [1.5, 1, 1, 1]}, "baseColorFactor must be 0 to 1"),
        (
            "base_negative",
            "pbrMetallicRoughness",
            {"baseColorFactor": [-0.5, 1, 1, 1]},
            "baseColorFactor must be 0 to 1",
        ),
        ("emissive_over", "emissiveFactor", [2, 0, 0], "emissiveFactor must be 0 to 1"),
    ]
    for label, key, value, msg in material_values:
        g = tri()
        g.doc["materials"] = [{key: value}]
        g.doc["meshes"][0]["primitives"][0]["material"] = 0
        yield case(
            f"gltf.material.{label}",
            "GLTF-C49",
            label.replace("_", " "),
            g,
            Refuse("material '\\(unnamed\\)': " + re.escape(msg)),
        )
    g = tri()
    g.doc["materials"] = [{"pbrMetallicRoughness": {"baseColorFactor": [0.25, 0.5, 0.75, 1.0], "metallicFactor": 0.0}}]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.material.base_factor_kept",
        "GLTF-S17",
        "a base colour factor is kept",
        g,
        built(nummaterials="1", mats="re:^%:0:0:0:0:0.25,0.5,0.75,1"),
    )
    g = tri()
    g.doc["materials"] = [
        {
            "name": "steel",
            "alphaMode": "MASK",
            "alphaCutoff": 0.25,
            "doubleSided": True,
            "pbrMetallicRoughness": {"metallicFactor": 2.0},
        }
    ]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.material.modes_and_defaults",
        "GLTF-S17",
        "alpha mode MASK, double sided; a metallic of 2 becomes 0",
        g,
        built(nummaterials="1", mats="re:^steel:1:1:0:0:1,1,1,1"),
    )
    g = tri()
    g.doc["materials"] = [{"pbrMetallicRoughness": {"metallicFactor": 0.5}}]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.material.spec",
        "GLTF-S17",
        "metallic over 0.01 sets the specular term",
        g,
        built(nummaterials="1", mats="re:^%:0:0:0:1:"),
    )

    # images
    def image_case(label: str, image: dict[str, Any], msg: str | None) -> Case:
        g = tri()
        g.doc["images"] = [image]
        g.doc["textures"] = [{"source": 0}]
        g.doc["materials"] = [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}]
        g.doc["meshes"][0]["primitives"][0]["material"] = 0
        want: Expect = built(nummaterials="1", meshes="0:0:3:1") if msg is None else Refuse(msg)
        return case(
            f"gltf.image.{label}",
            "GLTF-C47" if "path" in label else "GLTF-C46",
            label.replace("_", " "),
            g,
            want,
        )

    png = "data:image/png;base64,iVBORw0KGgo="
    yield image_case("data_png", {"uri": png}, None)
    yield image_case("data_jpeg", {"uri": "data:image/jpeg;base64,/9j/4AAQ"}, None)
    yield image_case("data_not_base64", {"uri": "data:image/png,abc"}, r"a data: URI must be base64")
    g = tri()
    g.doc["textures"] = [{}]
    g.doc["materials"] = [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    yield case(
        "gltf.image.texture_no_source",
        "GLTF-C46",
        "a texture with no source at all: the parser's validation does not look at textures",
        g,
        Refuse(r"material '\?': the base colour texture has no PNG or JPEG image source"),
    )
    yield image_case("data_other_media", {"uri": "data:image/webp;base64,AAAA"}, r"only PNG and JPEG are supported")
    yield from missing_image_cases()
    yield image_case("no_source", {}, r"glTF|has no data")
    yield image_case("bufferview_no_mime", {"bufferView": 0}, r"only PNG and JPEG are supported|has no data")
    yield image_case(
        "mime_upper", {"uri": "x.png", "mimeType": "IMAGE/PNG"}, r"only PNG and JPEG are supported|not found"
    )
    yield image_case("path_escape", {"uri": "../../../x.png"}, r"leaves the game directory")
    yield image_case("path_drive", {"uri": "C:/x.png"}, r"only relative paths with '/'")
    yield image_case("path_too_long", {"uri": "a/" * 70 + "x.png"}, r"the image uri is too long")
    yield image_case("tiny_data", {"uri": "data:image/png;base64,AAAA"}, None)
    # announcements
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["attributes"]["COLOR_0"] = g.accessor([(1.0, 1.0, 1.0, 1.0)] * 3, typ="VEC4")
    yield case(
        "gltf.announce.color0",
        "GLTF-C50",
        "COLOR_0 is not drawn: one line",
        g,
        Ok({**STATIC, "diag": "re:^3:COLOR_0 \\(vertex colours\\) on 1 primitive"}),
    )


PNG_BYTES = b"\x89PNG\r\n\x1a\n" + bytes(16)
IMAGE_SLOTS = (  # (the slot's name in the messages, where its textureInfo goes in the material)
    ("base colour", ("pbrMetallicRoughness", "baseColorTexture")),
    ("metallic-roughness", ("pbrMetallicRoughness", "metallicRoughnessTexture")),
    ("emissive", ("emissiveTexture",)),
    ("normal", ("normalTexture",)),
    ("occlusion", ("occlusionTexture",)),
)


def image_in_slot(slot: int, image: dict[str, Any]) -> Glb:
    """the triangle with a material whose texture in one slot is this image"""
    g = tri()
    g.doc["images"] = [image]
    g.doc["textures"] = [{"source": 0}]
    node: dict[str, Any] = {}
    where = IMAGE_SLOTS[slot][1]
    target = node
    for key in where[:-1]:
        target = target.setdefault(key, {})
    target[where[-1]] = {"index": 0}
    g.doc["materials"] = [node]
    g.doc["meshes"][0]["primitives"][0]["material"] = 0
    return g


def missing_image_cases() -> Iterator[Case]:
    """a texture whose image file is not there is drawn as if the material named no texture in that slot"""
    for slot, (label, _) in enumerate(IMAGE_SLOTS):
        said = (
            r"re:^3:image 'img' \("
            + label
            + r" of material '\?'\): models/gen/nothere\.png not found \(drawn without it\)$"
        )
        yield case(
            f"gltf.image.file_missing_{label.replace(' ', '_').replace('-', '_')}",
            "GLTF-S40",
            f"the {label} image file is not there: the slot has no image, one line",
            image_in_slot(slot, {"uri": "nothere.png", "name": "img"}),
            built(nummaterials="1", meshes="0:0:3:1", imgfiles="-,-,-,-,-", diag=said),
        )
    name = "gltf.image.file_missing_text_form"
    data, files = text_form(image_in_slot(0, {"uri": "nothere.png", "name": "img"}), name)
    yield case(
        name,
        "GLTF-S40",
        "a .gltf whose base colour image file is not there: the slot has no image, one line",
        data,
        built(
            nummaterials="1",
            meshes="0:0:3:1",
            imgfiles="-,-,-,-,-",
            diag=r"re:^3:image 'img' \(base colour of material '\?'\): "
            r"models/gen/nothere\.png not found \(drawn without it\)$",
        ),
        ext="gltf",
        files=files,
    )
    found = ",".join("models/gen/found.png" if t == 0 else "-" for t in range(5))
    yield case(
        "gltf.image.file_found",
        "GLTF-S40",
        "an image file that is there is read from its place",
        image_in_slot(0, {"uri": "found.png", "name": "img"}),
        built(nummaterials="1", meshes="0:0:3:1", imgfiles=found, diag="-"),
        files={"models/gen/found.png": PNG_BYTES},
    )
    yield case(
        "gltf.image.file_found_unsupported",
        "GLTF-S40",
        "an image file that is there but is not PNG or JPEG is still refused",
        image_in_slot(0, {"uri": "found.webp", "name": "img"}),
        Refuse(r"image 'img' \(base colour of material '\?'\) is of an unknown type: only PNG and JPEG are supported"),
        files={"models/gen/found.webp": PNG_BYTES},
    )
    g = image_in_slot(0, {"uri": "nothere.png", "name": "img"})
    g.doc["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"] = [0.25, 0.5, 0.75, 1]
    yield case(
        "gltf.image.file_missing_keeps_factor",
        "GLTF-S40",
        "a missing base colour image leaves the material's base colour factor",
        g,
        built(nummaterials="1", mats="re:^%:0:0:0:1:0.25,0.5,0.75,1", imgfiles="-,-,-,-,-"),
    )


# ---- static meshes, morph targets (tables S01 to S24) ----


def prim_attr(g: Glb, key: str, values: Any, comp: int = gltf.FLOAT, typ: str = "VEC3") -> Glb:  # noqa: ANN401
    """replace one attribute of the first primitive by new values"""
    g.doc["meshes"][0]["primitives"][0]["attributes"][key] = g.accessor(values, comp, typ)
    return g


def with_node(g: Glb, extras: dict[str, Any]) -> Glb:
    g.doc["nodes"][0]["extras"] = extras
    return g


def with_indices(g: Glb, values: list[int]) -> Glb:
    g.doc["meshes"][0]["primitives"][0]["indices"] = g.accessor(values, gltf.USHORT, "SCALAR")
    return g


def two_primitives() -> Glb:
    g = tri()
    g.doc["meshes"][0]["primitives"].append(dict(g.doc["meshes"][0]["primitives"][0]))
    return g


def static_cases() -> Iterator[Case]:  # noqa: PLR0915
    g = tri()
    g.doc["meshes"][0]["primitives"] = []
    yield case(
        "gltf.mesh.no_primitives",
        "GLTF-S01",
        "a mesh of no primitives",
        g,
        refuse("node 'tri': mesh without primitives"),
    )
    for mode, label in ((0, "points"), (1, "lines"), (3, "line_strip"), (5, "strip"), (6, "fan")):
        g = tri()
        g.doc["meshes"][0]["primitives"][0]["mode"] = mode
        yield case(
            f"gltf.mesh.mode_{label}",
            "GLTF-S02",
            f"primitive mode {mode}",
            g,
            refuse("primitive 0 is not a triangle list"),
        )
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["mode"] = 4
    yield case("gltf.mesh.mode_4", "GLTF-S02", "mode 4 is triangles", g, built())
    g = tri()
    del g.doc["meshes"][0]["primitives"][0]["attributes"]["POSITION"]
    yield case("gltf.mesh.no_position", "GLTF-S03", "no POSITION", g, refuse("primitive 0 has no POSITION (vec3)"))
    g = tri()
    del g.doc["meshes"][0]["primitives"][0]["attributes"]["NORMAL"]
    yield case("gltf.mesh.no_normal", "GLTF-S03", "no NORMAL", g, refuse("primitive 0 has no NORMAL (vec3)"))
    yield case(
        "gltf.mesh.normal_vec2",
        "GLTF-S03",
        "a NORMAL of VEC2",
        prim_attr(tri(), "NORMAL", gltf.UVS, typ="VEC2"),
        refuse("primitive 0 has no NORMAL (vec3)"),
    )
    yield case("gltf.mesh.no_texcoord", "GLTF-S04", "no TEXCOORD: s, t are 0", tri(uv=False), built())
    yield case(
        "gltf.mesh.texcoord_vec3",
        "GLTF-S04",
        "TEXCOORD_0 of VEC3",
        prim_attr(tri(), "TEXCOORD_0", gltf.POSITIONS),
        refuse("primitive 0: its TEXCOORD set is not a vec2"),
    )
    yield case(
        "gltf.mesh.texcoord_bad_value",
        "GLTF-S04",
        "a NaN texture coordinate is refused (it used to become 0, 0)",
        prim_attr(tri(), "TEXCOORD_0", [(float("nan"), 0.0), (1e7, 0.0), (0.0, 1.0)], typ="VEC2"),
        refuse("node 'tri' primitive 0: vertex 0 has a texture coordinate that is not finite or out of range"),
    )
    g = prim_attr(tri(), "JOINTS_0", [(0, 0, 0, 0)] * 3, gltf.UBYTE, "VEC4")
    prim_attr(g, "WEIGHTS_0", [(1.0, 0.0, 0.0, 0.0)] * 3, gltf.FLOAT, "VEC4")
    yield case(
        "gltf.mesh.joints_without_skin",
        "GLTF-S05",
        "JOINTS_0 and WEIGHTS_0 on a node with no skin",
        g,
        Refuse(r"the primitive has JOINTS_0 / WEIGHTS_0 but its mesh node has no skin"),
    )
    # positions and axes
    rest = [(0.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
    for label, value, want in (
        ("1e7", 1e7, refuse("a vertex position is not finite or out of range")),
        ("under_1e7", 9999999.0, built()),
        ("nan", float("nan"), refuse("a vertex position is not finite or out of range")),
        ("inf", float("inf"), refuse("a vertex position is not finite or out of range")),
    ):
        yield case(
            f"gltf.mesh.position_{label}",
            "GLTF-S12",
            f"a position of {label}",
            prim_attr(tri(), "POSITION", [(value, 0.0, 0.0), *rest]),
            want,
        )
    yield case(
        "gltf.mesh.axes",
        "GLTF-S11",
        "(1, 2, 3) becomes (1, -3, 2)",
        prim_attr(tri(), "POSITION", [(1.0, 2.0, 3.0), *rest]),
        built(pos0="re:^1:-3:2;"),
    )
    g = tri()
    g.doc["nodes"][0]["translation"] = [1.0, 2.0, 3.0]
    yield case(
        "gltf.mesh.node_translation", "GLTF-S11", "the node's world matrix is applied", g, built(pos0="re:^1:-3:2;")
    )
    g = tri()
    g.doc["nodes"][0]["scale"] = [2.0, 2.0, 2.0]
    yield case("gltf.mesh.node_scale", "GLTF-S11", "a scale of 2", g, built(pos0="re:^0:-?0:0;2:-?0:0;0:-?0:2$"))
    g = tri()
    g.doc["nodes"][0]["scale"] = [-1.0, 1.0, 1.0]
    yield case(
        "gltf.mesh.node_mirrored",
        "GLTF-S14",
        "a negative determinant inverts the winding choice",
        g,
        built(indexes="0,1,2"),
    )
    g = tri()
    g.doc["nodes"][0]["scale"] = [-1.0, 1.0, 1.0]
    g.doc["nodes"][0]["extras"] = {"kingpin": {"winding_reversed": False}}
    yield case(
        "gltf.mesh.node_mirrored_false", "GLTF-S14", "mirrored and winding_reversed false", g, built(indexes="0,2,1")
    )
    yield case(
        "gltf.mesh.normals_bad",
        "GLTF-S13",
        "zero, NaN and long normals do not refuse",
        prim_attr(tri(), "NORMAL", [(0.0, 0.0, 0.0), (float("nan"), 0.0, 0.0), (0.0, 0.0, 2.0)]),
        built(badnormals="re:^[1-3]$"),
    )
    yield case(
        "gltf.index.duplicates_kept",
        "GLTF-S07",
        "a duplicate and a degenerate triangle are kept",
        with_indices(tri(), [0, 1, 2, 0, 1, 2, 1, 1, 1]),
        built(numtris="3", numindexes="9", indexes="0,2,1,0,2,1,1,1,1"),
    )
    yield case(
        "gltf.vertices.shared_set",
        "GLTF-S08",
        "two primitives on the same accessors share one set",
        two_primitives(),
        Ok({"numposeverts": "3", "numverts": "3", "numtris": "2"}),
    )
    # frames and morph targets
    two = alias.minimal(frames=2)
    yield case(
        "gltf.frames.original_two",
        "GLTF-S19",
        "a static replacement of an original of two frames",
        tri(),
        refuse("the replacement has 1 frame (no morph targets, no weights animation), the original 2"),
        orig=two,
    )
    yield case(
        "gltf.morph.targets_two",
        "GLTF-S20",
        "two targets for two frames",
        gltf.morphed(2),
        Ok({"numframes": "2", "numposeverts": "3", "skeletal": "0"}),
        orig=two,
    )
    yield case(
        "gltf.morph.targets_three_for_two",
        "GLTF-S20",
        "three targets, the original has two frames",
        gltf.morphed(3),
        Refuse(r"node 'tri' has 3 morph targets \(one per frame\), the original 2 frames"),
        orig=two,
    )
    g = gltf.morphed(2)
    g.doc["meshes"][0]["primitives"][0]["targets"][0]["POSITION"] = g.accessor(gltf.UVS, typ="VEC2")
    yield case(
        "gltf.morph.target_vec2",
        "GLTF-S20",
        "a target POSITION of VEC2",
        g,
        refuse("morph target 0: POSITION / NORMAL are not vec3"),
        orig=two,
    )
    g = gltf.morphed(2)
    del g.doc["meshes"][0]["primitives"][0]["targets"][1]["NORMAL"]
    yield case(
        "gltf.morph.target_no_normal",
        "GLTF-S20",
        "a target with no NORMAL has zero delta",
        g,
        Ok({"numframes": "2"}),
        orig=two,
    )
    g = gltf.morphed(2)
    g.doc["meshes"][0]["extras"] = {"targetNames": ["open", "shut"]}
    yield case(
        "gltf.morph.target_names",
        "GLTF-S23",
        "frame names from mesh.extras.targetNames",
        g,
        Ok({"numframes": "2", "framenames": "open;shut"}),
        orig=two,
    )
    g = gltf.morphed(2)
    g.doc["meshes"][0]["extras"] = {"targetNames": ["a" * 40, "b"]}
    yield case(
        "gltf.morph.target_name_cut",
        "GLTF-S23",
        "a long frame name is cut to the field",
        g,
        Ok({"numframes": "2", "framenames": "re:^a{15,16};b$"}),
        orig=two,
    )
    yield case(
        "gltf.morph.key_bad",
        "GLTF-S21",
        "morph is not frames or animation",
        with_node(gltf.morphed(2), {"kingpin": {"morph": "sideways"}}),
        Refuse(r"morph must be"),
        orig=two,
    )
    yield case(
        "gltf.morph.animation_without_targets",
        "GLTF-S21",
        "morph animation on a mesh with no targets",
        with_node(tri(), {"kingpin": {"morph": "animation"}}),
        Refuse(r"extras\.kingpin\.morph is  animation  but the mesh has no morph targets"),
        orig=two,
    )
    yield case(
        "gltf.morph.animation_no_channel",
        "GLTF-S21",
        "morph animation with no weights channel",
        with_node(gltf.morphed(2), {"kingpin": {"morph": "animation"}}),
        Refuse(r"no animation has a weights channel for node 'tri'"),
        orig=two,
    )
    g = gltf.morphed(2)
    gltf.one_hot_animation(g, 2)
    yield case(
        "gltf.morph.one_hot_is_frames",
        "GLTF-S21",
        "one-hot weights at frame k are read as frames",
        g,
        Ok({"numframes": "2"}),
        orig=two,
    )
    g = gltf.morphed(2)
    gltf.one_hot_animation(g, 2)
    yield case(
        "gltf.morph.animation_key",
        "GLTF-S21",
        "morph animation is sampled",
        with_node(g, {"kingpin": {"morph": "animation"}}),
        Ok({"numframes": "2"}),
        orig=two,
    )
    yield case(
        "gltf.morph.frames_key",
        "GLTF-S21",
        "morph frames needs no animation",
        with_node(gltf.morphed(2), {"kingpin": {"morph": "frames"}}),
        Ok({"numframes": "2"}),
        orig=two,
    )
    g = gltf.morphed(2)
    sampler = {
        "input": g.accessor([0.0, 0.1], gltf.FLOAT, "SCALAR"),
        "output": g.accessor([0.5, 0.5, 0.5, 0.5], gltf.FLOAT, "SCALAR"),
        "interpolation": "LINEAR",
    }
    g.add("animations", {"samplers": [sampler], "channels": [{"sampler": 0, "target": {"node": 0, "path": "weights"}}]})
    yield case(
        "gltf.morph.ambiguous",
        "GLTF-S21",
        "targets equal frames and the animation is not one-hot",
        g,
        Refuse(
            r"the mesh has 2 morph targets and the original 2 frames, "
            r"and its weights animation is not one target per frame"
        ),
        orig=two,
    )
    g = gltf.morphed(3)
    gltf.one_hot_animation(g, 3)
    yield case(
        "gltf.morph.animation_more_targets",
        "GLTF-S22",
        "three targets sampled at the times of two frames",
        with_node(g, {"kingpin": {"morph": "animation"}}),
        Ok({"numframes": "2"}),
        orig=two,
    )


# ---- skinned meshes, clips and the frame mapping (tables K01 to K36) ----

SKEL = {"skeletal": "1", "joints": "2", "clips": "1"}


def skel(**over: str) -> Ok:
    """what a good load of the skinned strip reports (plus these changes)"""
    return Ok(
        {"skeletal": "1", "numposeverts": "4", "numtris": "2", "numindexes": "6", "joints": "2", "clips": "1", **over}
    )


def sk(**kw: Any) -> Glb:  # noqa: ANN401
    return gltf.skinned(**kw)


def sk_attr(g: Glb, key: str, values: Any, comp: int = gltf.FLOAT, typ: str = "VEC4") -> Glb:  # noqa: ANN401
    g.doc["meshes"][0]["primitives"][0]["attributes"][key] = g.accessor(values, comp, typ)
    return g


def sk_joints(values: Any, comp: int = gltf.UBYTE) -> Glb:  # noqa: ANN401
    return sk_attr(sk(), "JOINTS_0", values, comp)


def sk_weights(values: Any) -> Glb:  # noqa: ANN401
    return sk_attr(sk(), "WEIGHTS_0", values)


def frames_text(text: str, **kw: Any) -> Glb:  # noqa: ANN401
    g = sk(**kw)
    g.doc["nodes"][0]["extras"] = {"kingpin": {"frames": text}}
    return g


def mapping(name: str, part: str, doc: str, text: str, want: Expect) -> Case:
    return Case(
        name,
        part,
        doc,
        text.encode(),
        want,
        "n/a",
        loader="gltffn",
        folder="models/gen",
        ext="txt",
        args={"fn": "mapping"},
    )


def names(  # noqa: PLR0917
    name: str, part: str, doc: str, fn: str, lines: Sequence[str], want: str
) -> Case:
    return Case(
        name,
        part,
        doc,
        "\n".join(lines).encode(),
        Ok({"values": want}),
        "n/a",
        loader="gltffn",
        folder="models/gen",
        ext="txt",
        args={"fn": fn},
    )


def skinned_cases() -> Iterator[Case]:  # noqa: PLR0915
    yield case("gltf.skin.valid", "GLTF-K01", "the skinned strip: the plain good load", sk(), skel(clipnames="bend:1"))
    # which skin, joint counts
    g = sk()
    g.add(
        "skins",
        {
            "joints": [1],
            "inverseBindMatrices": g.accessor(
                [(1.0,) + (0.0,) * 4 + (1.0,) + (0.0,) * 4 + (1.0,) + (0.0,) * 4 + (1.0,)], gltf.FLOAT, "MAT4"
            ),
        },
    )
    yield case("gltf.skin.unused_skin_ignored", "GLTF-K01", "a second skin that no node uses is never read", g, skel())
    g = sk()
    g.add("nodes", {"mesh": 0, "skin": 1, "name": "other"})
    g.add("skins", {"joints": [1, 2], "inverseBindMatrices": 5})
    g.doc["scenes"] = [{"nodes": [0, 1, 3]}]
    yield case(
        "gltf.skin.two_skins",
        "GLTF-K02",
        "two nodes with different skins",
        g,
        Refuse(r"mesh nodes 'bar' and 'other' use different skins: one skeleton per model"),
    )
    g = sk()
    g.doc["skins"][0]["joints"] = []
    yield case(
        "gltf.skin.no_joints",
        "GLTF-K03",
        "a skin of no joints",
        g,
        Refuse(r"glTF validation|the skin has 0 joints \(1 to 255 supported\)"),
    )
    yield case(
        "gltf.skin.joints_255", "GLTF-K03", "255 joints", sk(joints=255), skel(joints="255", numtris="2", clips="1")
    )
    yield case(
        "gltf.skin.joints_256",
        "GLTF-K03",
        "256 joints",
        sk(joints=256),
        refuse("the skin has 256 joints (1 to 255 supported)"),
    )
    g = sk()
    del g.doc["skins"][0]["inverseBindMatrices"]
    yield case(
        "gltf.skin.no_ibm", "GLTF-K04", "no inverse bind matrices", g, Refuse(r"the skin has no inverse bind matrices")
    )
    g = sk()
    g.doc["skins"][0]["inverseBindMatrices"] = g.accessor(gltf.POSITIONS)
    yield case(
        "gltf.skin.ibm_not_mat4",
        "GLTF-K04",
        "inverse bind matrices that are not MAT4",
        g,
        Refuse(r"glTF validation|the skin has no inverse bind matrices"),
    )
    for label, bad in (("nan", float("nan")), ("inf", float("inf")), ("1e7", 1e7)):
        g = sk()
        ibm = [(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, bad, 0.0, 0.0, 1.0)] * 2
        g.doc["skins"][0]["inverseBindMatrices"] = g.accessor(ibm, gltf.FLOAT, "MAT4")
        yield case(
            f"gltf.skin.ibm_{label}",
            "GLTF-K05",
            f"an inverse bind matrix with {label}",
            g,
            Refuse(r"inverse bind matrix \d is not finite"),
        )
    # JOINTS_0 / WEIGHTS_0
    g = sk()
    del g.doc["meshes"][0]["primitives"][0]["attributes"]["JOINTS_0"]
    yield case(
        "gltf.skin.no_joints_attr",
        "GLTF-K06",
        "no JOINTS_0",
        g,
        Refuse(r"primitive 0 of a skinned mesh has no JOINTS_0 / WEIGHTS_0"),
    )
    g = sk()
    del g.doc["meshes"][0]["primitives"][0]["attributes"]["WEIGHTS_0"]
    yield case(
        "gltf.skin.no_weights_attr",
        "GLTF-K06",
        "no WEIGHTS_0",
        g,
        Refuse(r"primitive 0 of a skinned mesh has no JOINTS_0 / WEIGHTS_0"),
    )
    yield case(
        "gltf.skin.joints_vec3",
        "GLTF-K06",
        "JOINTS_0 of VEC3",
        sk_attr(sk(), "JOINTS_0", [(0, 0, 0)] * 4, gltf.UBYTE, "VEC3"),
        Refuse(r"primitive 0: JOINTS_0 / WEIGHTS_0 are not vec4"),
    )
    yield case(
        "gltf.skin.joints_float",
        "GLTF-K06",
        "JOINTS_0 of float",
        sk_attr(sk(), "JOINTS_0", [(0.0, 0.0, 0.0, 0.0)] * 4, gltf.FLOAT, "VEC4"),
        Refuse(r"primitive 0: JOINTS_0 is not unsigned byte or short"),
    )
    yield case(
        "gltf.skin.joints_u16",
        "GLTF-K06",
        "JOINTS_0 as unsigned short",
        sk_joints([(0, 0, 0, 0), (0, 0, 0, 0), (1, 0, 0, 0), (1, 0, 0, 0)], gltf.USHORT),
        skel(),
    )
    g = sk_attr(sk(), "WEIGHTS_0", [(255, 0, 0, 0)] * 4, gltf.UBYTE)
    g.doc["accessors"][-1]["normalized"] = True
    yield case("gltf.skin.weights_u8", "GLTF-K06", "WEIGHTS_0 as normalised unsigned byte", g, skel())
    yield case(
        "gltf.skin.joints_1",
        "GLTF-K07",
        "JOINTS_1",
        sk_attr(sk(), "JOINTS_1", [(0, 0, 0, 0)] * 4, gltf.UBYTE),
        Refuse(r"more than 4 joint influences per vertex \(JOINTS_1\) are not supported"),
    )
    g = sk()
    g.doc["meshes"][0]["primitives"][0]["targets"] = [{"POSITION": g.accessor([(0.0, 0.0, 0.0)] * 4)}]
    yield case(
        "gltf.skin.morph_targets",
        "GLTF-K08",
        "a skinned mesh with morph targets",
        g,
        refuse("a skinned mesh with morph targets is not supported"),
    )
    # a static mesh node in a skinned file
    g = sk()
    g.add("nodes", {"mesh": 0, "name": "prop"})
    g.doc["nodes"][1].setdefault("children", []).append(3)
    g.doc["scenes"] = [{"nodes": [0, 1]}]
    del g.doc["nodes"][3]["mesh"]
    yield case("gltf.skin.static_node_none", "GLTF-K09", "a node without a mesh under a joint", g, skel())
    g = sk_attr(tri(), "JOINTS_0", [(0, 0, 0, 0)] * 3, gltf.UBYTE)
    sk_attr(g, "WEIGHTS_0", [(1.0, 0.0, 0.0, 0.0)] * 3)
    yield case("gltf.skin.static_with_weights", "GLTF-S05", "weights on a node with no skin", g, Refuse(r"has no skin"))
    # attributes
    g = sk()
    g.doc["meshes"][0]["primitives"][0]["mode"] = 5
    yield case(
        "gltf.skin.mode_strip", "GLTF-K10", "a strip primitive", g, Refuse(r"primitive 0 is not a triangle list")
    )
    g = sk()
    del g.doc["meshes"][0]["primitives"][0]["attributes"]["NORMAL"]
    yield case("gltf.skin.no_normal", "GLTF-K10", "no NORMAL", g, Refuse(r"primitive 0 has no NORMAL \(vec3\)"))
    yield case(
        "gltf.skin.counts_differ",
        "GLTF-K10",
        "NORMAL with fewer elements",
        sk_attr(sk(), "NORMAL", [(0.0, 0.0, 1.0)] * 3, typ="VEC3"),
        Refuse(r"primitive 0: attribute counts differ|glTF validation"),
    )
    # joint index, weights
    yield case(
        "gltf.skin.joint_index_over",
        "GLTF-K11",
        "a joint index equal to the joint count",
        sk_joints([(0, 0, 0, 0), (0, 0, 0, 0), (2, 0, 0, 0), (1, 0, 0, 0)]),
        Refuse(r"vertex 2: joint index 2 is outside the skin \(2 joints\)"),
    )
    yield case(
        "gltf.skin.joint_index_in_zero_weight_slot",
        "GLTF-K11",
        "an index outside the skin in a slot of weight 0",
        sk_joints([(0, 9, 0, 0), (0, 0, 0, 0), (1, 0, 0, 0), (1, 0, 0, 0)]),
        Refuse(r"vertex 0: joint index 9 is outside the skin \(2 joints\)"),
    )
    for label, w, msg in (
        ("negative", (-0.5, 1.5, 0.0, 0.0), r"vertex 0: weight -0\.5 is not in 0\.\.1"),
        ("over_1", (1.5, 0.0, 0.0, 0.0), r"vertex 0: weight 1\.5 is not in 0\.\.1"),
        ("sum_low", (0.5, 0.0, 0.0, 0.0), r"vertex 0: the weights sum to 0\.5, not 1"),
        ("sum_zero", (0.0, 0.0, 0.0, 0.0), r"vertex 0: the weights sum to 0, not 1"),
        ("sum_099", (0.99, 0.0, 0.0, 0.0), r"vertex 0: the weights sum to 0\.99, not 1"),
        (
            "sum_101",
            (1.01, 0.0, 0.0, 0.0),
            r"vertex 0: (the weights sum to 1\.01, not 1|weight 1\.01 is not in 0\.\.1)",
        ),
    ):
        yield case(
            f"gltf.skin.weights_{label}",
            "GLTF-K12",
            f"weights {label}",
            sk_weights([w] + [(1.0, 0.0, 0.0, 0.0)] * 3),
            Refuse(msg),
        )
    yield case(
        "gltf.skin.weights_split",
        "GLTF-K13",
        "two joints at half weight each, and a duplicate joint",
        sk_attr(sk_joints([(0, 1, 1, 0)] * 4), "WEIGHTS_0", [(0.25, 0.25, 0.5, 0.0)] * 4),
        skel(),
    )
    yield case(
        "gltf.skin.position_nan",
        "GLTF-K14",
        "a NaN position",
        sk_attr(sk(), "POSITION", [(float("nan"), 0.0, 0.0), *gltf.POSITIONS[:2], (1.0, 1.0, 0.0)], typ="VEC3"),
        refuse("a vertex position is not finite or out of range"),
    )
    # triangles
    g = sk()
    g.doc["meshes"][0]["primitives"][0]["indices"] = g.accessor([0, 1, 4], gltf.USHORT, "SCALAR")
    yield case(
        "gltf.skin.index_outside",
        "GLTF-K16",
        "an index of 4 in four vertices",
        g,
        Refuse(r"index 4 outside the vertex array|glTF validation"),
    )
    yield case("gltf.skin.no_triangles", "GLTF-K16", "two indices", with_indices(sk(), [0, 1]), refuse("no triangles"))
    yield case(
        "gltf.skin.trailing_indices",
        "GLTF-K16",
        "seven indices lose the last",
        with_indices(sk(), [0, 1, 2, 2, 1, 3, 0]),
        skel(),
    )
    # joints
    g = sk()
    g.doc["nodes"][1]["matrix"] = [1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0, 0, 0, 0, 0, 1.0]
    del g.doc["nodes"][1]["translation"]
    yield case(
        "gltf.skin.joint_matrix",
        "GLTF-K18",
        "a joint placed by a matrix",
        g,
        Refuse(r"joint 0 \(j0\) is placed by a matrix"),
    )
    g = sk()
    g.doc["nodes"][1]["rotation"] = [0.0, 0.0, 0.0, 0.0]
    yield case(
        "gltf.skin.joint_rotation_zero",
        "GLTF-K18",
        "a rotation of zero length",
        g,
        Refuse(r"joint 0 has a rotation that is not a quaternion"),
    )
    g = sk()
    g.doc["nodes"][1]["rotation"] = [0.0, 0.0, 0.0, 2.0]
    yield case("gltf.skin.joint_rotation_long", "GLTF-K18", "a quaternion of length 2 is normalised", g, skel())
    g = sk()
    g.doc["nodes"][1]["scale"] = [1.0, 3.0, 0.5]
    yield case("gltf.skin.joint_scale_free", "GLTF-K18", "a non-uniform scale is accepted", g, skel())
    # clips
    g = sk()
    g.doc["animations"] = [dict(g.doc["animations"][0], name=f"c{i}") for i in range(64)]
    yield case("gltf.clips.64", "GLTF-K21", "64 animations", g, skel(clips="64"))
    g = sk()
    g.doc["animations"] = [dict(g.doc["animations"][0], name=f"c{i}") for i in range(65)]
    yield case(
        "gltf.clips.65", "GLTF-K21", "65 animations", g, Refuse(r"the file has 65 animation clips, the limit is 64")
    )
    g = sk()
    g.doc["animations"][0]["name"] = "x" * 40
    yield case(
        "gltf.clips.name_cut", "GLTF-K22", "a clip name over 31 characters is cut", g, skel(clipnames="re:^x{31}:1$")
    )
    g = sk()
    del g.doc["animations"][0]["name"]
    yield case("gltf.clips.name_empty", "GLTF-K22", "an unnamed clip is clip0", g, skel(clipnames="clip0:1"))
    g = sk()
    g.doc["animations"] = []
    yield case(
        "gltf.clips.none", "GLTF-K28", "a skinned file with no animation: the rest pose", g, skel(clips="0", ranges="0")
    )

    # key times and values
    def clip_with(times: list[float], values: list[Any]) -> Glb:
        g = sk()
        a = g.doc["animations"][0]
        a["samplers"][0]["input"] = g.accessor(times, gltf.FLOAT, "SCALAR")
        a["samplers"][0]["output"] = g.accessor(values, gltf.FLOAT, "VEC4")
        return g

    q0, q1 = (0.0, 0.0, 0.0, 1.0), (0.0, 0.3826834, 0.0, 0.9238795)
    yield case(
        "gltf.keys.decreasing",
        "GLTF-K26",
        "key times that decrease",
        clip_with([0.5, 0.25], [q0, q1]),
        Refuse(r"animation bend: keyframe times are not increasing"),
    )
    yield case(
        "gltf.keys.negative",
        "GLTF-K26",
        "a negative key time",
        clip_with([-1.0, 0.5], [q0, q1]),
        Refuse(r"keyframe times are not increasing"),
    )
    yield case(
        "gltf.keys.1e6",
        "GLTF-K26",
        "a key time of 1e6",
        clip_with([0.0, 1e6], [q0, q1]),
        Refuse(r"keyframe times are not increasing"),
    )
    yield case(
        "gltf.keys.equal_ok",
        "GLTF-K26",
        "equal key times are fine",
        clip_with([0.0, 0.0], [q0, q1]),
        skel(clipnames="bend:0"),
    )
    yield case(
        "gltf.keys.first_above_zero",
        "GLTF-K26",
        "a first key above 0",
        clip_with([0.5, 1.0], [q0, q1]),
        skel(clipnames="bend:1"),
    )
    yield case(
        "gltf.keys.value_nan",
        "GLTF-K27",
        "a NaN key value",
        clip_with([0.0, 1.0], [q0, (float("nan"), 0.0, 0.0, 1.0)]),
        Refuse(r"animation bend: a keyframe value is not finite"),
    )
    yield case(
        "gltf.keys.rotation_zero",
        "GLTF-K27",
        "a rotation key of zero length",
        clip_with([0.0, 1.0], [q0, (0.0, 0.0, 0.0, 0.0)]),
        Refuse(r"animation bend: a rotation key is not a quaternion"),
    )
    g = sk()
    g.doc["animations"][0]["samplers"][0]["output"] = g.accessor([(0.0, 0.0, 0.0)] * 2, gltf.FLOAT, "VEC3")
    yield case(
        "gltf.keys.rotation_vec3",
        "GLTF-K24",
        "a rotation channel with VEC3 output",
        g,
        Refuse(r"animation bend: a channel has the wrong accessor types"),
    )
    for interp in ("STEP", "CUBICSPLINE"):
        g = sk()
        s = g.doc["animations"][0]["samplers"][0]
        s["interpolation"] = interp
        if interp == "CUBICSPLINE":
            s["output"] = g.accessor([q0, q0, q0, q1, q1, q1], gltf.FLOAT, "VEC4")
        yield case(f"gltf.keys.interp_{interp.lower()}", "GLTF-K25", interp, g, skel())
    g = sk()
    g.doc["animations"][0]["channels"].append({"sampler": 0, "target": {"node": 0, "path": "translation"}})
    g.doc["animations"][0]["samplers"][0]["output"] = g.accessor([q0, q1], gltf.FLOAT, "VEC4")
    yield case(
        "gltf.keys.channel_on_non_joint",
        "GLTF-K23",
        "a channel on a node that is not a joint is skipped",
        g,
        skel(clipnames="bend:1"),
    )
    # the frame mapping through the model
    two = alias.minimal(frames=2)
    ten = alias.minimal(frames=11)
    yield case(
        "gltf.map.default",
        "GLTF-K32",
        "no mapping: frame k plays the first clip at k / 10 s",
        sk(),
        skel(frame_range="0,0", frame_t="0,0.1", ranges="1"),
        orig=two,
    )
    yield case(
        "gltf.map.default_short_clip",
        "GLTF-K32",
        "the first clip is shorter than (nf - 1) * 0.1 s",
        sk(clip_seconds=0.05),
        Refuse(r"frame mapping: 'bend' ends at 0\.100 s, the clip is 0\.050 s long"),
        orig=two,
    )
    yield case(
        "gltf.map.range_frames",
        "GLTF-K29",
        "a mapping in extras.kingpin.frames",
        frames_text("range 0 2 bend 0 1"),
        skel(frame_range="0,0", frame_t="0,1", ranges="1"),
        orig=two,
    )
    yield case(
        "gltf.map.unknown_clip",
        "GLTF-K31",
        "a clip the file does not have",
        frames_text("range 0 2 walk 0 1"),
        Refuse(r"frame mapping names the clip 'walk', which the file does not have"),
        orig=two,
    )
    yield case(
        "gltf.map.past_frames",
        "GLTF-K31",
        "frames past the original's",
        frames_text("range 0 3 bend 0 1"),
        Refuse(r"frame mapping: frames 0 to 2, the original has 2"),
        orig=two,
    )
    yield case(
        "gltf.map.past_clip",
        "GLTF-K31",
        "an end past the clip",
        frames_text("range 0 2 bend 0 2"),
        Refuse(r"frame mapping: 'bend' ends at 2\.000 s, the clip is 1\.000 s long"),
        orig=two,
    )
    yield case(
        "gltf.map.clip_end_slack",
        "GLTF-K31",
        "an end 0.001 past the clip is accepted",
        frames_text("range 0 2 bend 0 1.001"),
        skel(),
        orig=two,
    )
    yield case(
        "gltf.map.overlap",
        "GLTF-K31",
        "a frame in two ranges",
        frames_text("range 0 2 bend 0 1; range 1 1 bend 0"),
        Refuse(r"frame mapping: frame 1 is in two ranges"),
        orig=two,
    )
    yield case(
        "gltf.map.partial",
        "GLTF-K33",
        "a frame outside every range",
        frames_text("range 0 1 bend 0"),
        skel(frame_range="0,-1", frame_t="0,0"),
        orig=two,
    )
    yield case(
        "gltf.map.syntax",
        "GLTF-K30",
        "a bad line through the model",
        frames_text("range 0 2"),
        Refuse(r"frame mapping line 1: expected 'range FIRST COUNT CLIP START \[END\]'"),
        orig=two,
    )
    yield case(
        "gltf.map.sidecar_wins",
        "GLTF-K29",
        "X.frames beside the model wins over extras",
        frames_text("range 0 2 walk 0 1"),
        skel(),
        orig=two,
        files={"models/gen/@.frames": b"range 0 2 bend 0 1\n"},
    )
    yield case(
        "gltf.map.sidecar_empty_falls_through",
        "GLTF-K29",
        "an empty sidecar falls through to extras",
        frames_text("range 0 1 bend 0"),
        skel(frame_range="0,-1"),
        orig=two,
        files={"models/gen/@.frames": b""},
    )
    yield case(
        "gltf.map.only_state_lines",
        "GLTF-K29",
        "only state lines: no range, every frame plays clip 0 at t = 0",
        frames_text("state idle 0"),
        skel(ranges="0", frame_range="-1,-1", frame_t="0,0"),
        orig=two,
    )
    yield case(
        "gltf.map.sidecar_65536",
        "GLTF-K29",
        "a sidecar of 65536 bytes is accepted",
        sk(),
        skel(),
        orig=two,
        files={"models/gen/@.frames": b"# " + b"x" * 65533 + b"\n"},
    )
    yield case(
        "gltf.map.sidecar_65537",
        "GLTF-K29",
        "a sidecar over 65536 bytes",
        sk(),
        Refuse(r"is larger than 65536 bytes"),
        orig=two,
        files={"models/gen/@.frames": b"#" * 65537},
    )
    yield case(
        "gltf.map.eleven_frames",
        "GLTF-K33",
        "the default mapping over 11 frames needs a clip of 1 s",
        sk(),
        skel(frame_range="re:^0(,0){10}$"),
        orig=ten,
    )


def mapping_cases() -> Iterator[Case]:
    yield mapping(
        "gltf.mapping.basic",
        "GLTF-K30",
        "the plain line",
        "range 0 10 walk 0 0.9",
        Ok({"n": "1", "ranges": "0:10:walk:0:0.9"}),
    )
    yield mapping(
        "gltf.mapping.no_end",
        "GLTF-K30",
        "no END: START + (COUNT - 1) * 0.1",
        "range 5 3 run 1",
        Ok({"ranges": "re:^5:3:run:1:1\\.2"}),
    )
    yield mapping(
        "gltf.mapping.dash_end", "GLTF-K30", "an END of -", "range 0 3 run 1 -", Ok({"ranges": "re:^0:3:run:1:1\\.2"})
    )
    yield mapping(
        "gltf.mapping.end_below_start",
        "GLTF-K30",
        "END below START is allowed",
        "range 0 3 run 2 1",
        Ok({"ranges": "0:3:run:2:1"}),
    )
    yield mapping(
        "gltf.mapping.seven_tokens", "GLTF-K30", "a seventh token is ignored", "range 0 3 run 0 1 extra", Ok({"n": "1"})
    )
    yield mapping(
        "gltf.mapping.eight_tokens",
        "GLTF-K30",
        "an eighth token",
        "range 0 3 run 0 1 a b",
        Refuse(r"frame mapping line 1: expected"),
    )
    yield mapping(
        "gltf.mapping.four_tokens",
        "GLTF-K30",
        "four tokens",
        "range 0 3 run",
        Refuse(r"frame mapping line 1: expected"),
    )
    yield mapping(
        "gltf.mapping.semicolon", "GLTF-K30", "a semicolon ends an item", "range 0 3 a 0; range 3 3 b 0", Ok({"n": "2"})
    )
    yield mapping("gltf.mapping.comment", "GLTF-K30", "a # comment", "# nothing\nrange 0 3 a 0 # tail", Ok({"n": "1"}))
    for word in ("use", "states", "state", "blend", "blendmode", "layer", "skin", "event", "mute"):
        yield mapping(
            f"gltf.mapping.skip_{word}",
            "GLTF-K30",
            f"the word {word} is skipped",
            f"{word} a b c\nrange 0 3 a 0",
            Ok({"n": "1"}),
        )
    yield mapping(
        "gltf.mapping.keyword_unknown",
        "GLTF-K30",
        "another keyword",
        "walk 0 3 a 0",
        Refuse(r"frame mapping line 1: expected"),
    )
    for label, text, why in (
        ("not_a_number", "range x 3 a 0", "a number is not valid"),
        ("first_1025", "range 1025 1 a 0", "frames 1025 + 1 out of range"),
        ("count_0", "range 0 0 a 0", "frames 0 + 0 out of range"),
        ("count_negative", "range 0 -1 a 0", "frames 0 + -1 out of range"),
        ("count_1025", "range 0 1025 a 0", "frames 0 + 1025 out of range"),
        ("count_word", "range 0 x a 0", "a number is not valid"),
        ("first_negative", "range -1 1 a 0", "frames -1 + 1 out of range"),
        ("start_1e6", "range 0 1 a 1000000", "a number is not valid"),
        ("start_negative", "range 0 1 a -1", "a number is not valid"),
        ("start_nan", "range 0 1 a nan", "a number is not valid"),
        ("start_word", "range 0 1 a soon", "a number is not valid"),
        ("end_1e6", "range 0 1 a 0 1e6", "a number is not valid"),
        ("end_negative", "range 0 1 a 0 -1", "a number is not valid"),
        ("end_nan", "range 0 1 a 0 nan", "a number is not valid"),
        ("end_word", "range 0 1 a 0 soon", "a number is not valid"),
    ):
        yield mapping(
            f"gltf.mapping.{label}", "GLTF-K30", text, text, Refuse("^" + re.escape(f"frame mapping line 1: {why}"))
        )
    for label, text, ranges in (
        ("first_1024", "range 1024 1 a 0", "1024:1:a:0:0"),
        ("count_1024", "range 0 1024 a 0", "0:1024:a:0:102.3"),
        ("start_999999", "range 0 1 a 999999", "0:1:a:999999:999999"),
        ("end_0", "range 0 1 a 0 0", "0:1:a:0:0"),
        ("end_999999", "range 0 1 a 0 999999", "0:1:a:0:999999"),
    ):
        yield mapping(f"gltf.mapping.{label}", "GLTF-K30", text, text, Ok({"n": "1", "ranges": ranges}))
    yield mapping(
        "gltf.mapping.ranges_1024",
        "GLTF-K30",
        "1024 ranges",
        ";".join("range 0 1 a 0" for _ in range(1024)),
        Ok({"n": "1024"}),
    )
    yield mapping(
        "gltf.mapping.ranges_1025",
        "GLTF-K30",
        "1025 ranges: refused with no line number",
        ";".join("range 0 1 a 0" for _ in range(1025)),
        Refuse(r"^frame mapping: too many ranges$"),
    )
    yield mapping("gltf.mapping.empty", "GLTF-K30", "empty text: no ranges", "", Ok({"n": "0"}))
    yield mapping(
        "gltf.mapping.bom",
        "GLTF-K30",
        "a BOM before the first range line is part of its word, not skipped",
        "﻿range 0 3 a 0",
        Refuse(r"^frame mapping line 1: expected 'range FIRST COUNT CLIP START \[END\]'"),
    )
    yield mapping(
        "gltf.mapping.bom_second_line",
        "GLTF-K30",
        "a BOM on the second line",
        "# x\n﻿range 0 3 a 0",
        Refuse(r"^frame mapping line 2: expected"),
    )
    for n in (31, 40):
        yield mapping(
            f"gltf.mapping.clip_{n}",
            "GLTF-K30",
            f"a clip name of {n} bytes is kept as its first 31",
            f"range 0 3 {'c' * n} 0",
            Ok({"n": "1", "ranges": f"0:3:{'c' * 31}:0:0.2"}),
        )
    yield mapping(
        "gltf.mapping.words_64",
        "GLTF-K30",
        "64 words are counted, and refused as a range line",
        "range 0 3 a 0" + " x" * 59,
        Refuse(r"^frame mapping line 1: expected"),
    )
    yield mapping(
        "gltf.mapping.words_65",
        "GLTF-K30",
        "the 65th word is too many items",
        "range 0 3 a 0" + " x" * 60,
        Refuse(r"^frame mapping line 1: too many items"),
    )
    yield mapping(
        "gltf.mapping.word_past_cut",
        "GLTF-K30",
        "a word past column 511 is cut, not read",
        "range 0 3 a 0" + " " * 600 + "x",
        Ok({"n": "1"}),
    )
    yield mapping(
        "gltf.mapping.capitals",
        "GLTF-K30",
        "RANGE and a skipped keyword in capitals",
        "STATE a b\nRANGE 0 3 a 0",
        Ok({"n": "1"}),
    )
    yield names(
        "gltf.names.subobject",
        "GLTF-C43",
        "Gltf_NameSubobject",
        "subobject",
        ["arm.sub1", "arm.sub12.001", "arm.sub", "arm", "x.sub31", "x.sub100000", ".sub3"],
        "1;12;-1;-1;31;-1;3",
    )
    yield names(
        "gltf.names.emitter",
        "GLTF-S25",
        "Gltf_EmitterNodeNumber",
        "emitter",
        [
            "emitter_0",
            "emitter_007",
            "emitter_0_type_102",
            "emitter_0abc",
            "emitter_123456",
            "Emitter_0",
            "emitter_",
            "emitter_1234567",
            "tri",
        ],
        "0;7;0;0;123456;-1;-1;-1;-1",
    )


# ---- emitters, fallback, lookup and the glTF-only model (tables S25 to S37) ----


def effect_orig(*entries: Sfxentry, defs: int = 2) -> alias.Alias:
    m = alias.minimal(mdx=True)
    m.sfxdefines = [Sfxdef(99 + i, 0, 0, 0, 0.0, 0, 1.0, 1, 1, 0, 1, 0, 1, 1, 1, 1, 0) for i in range(defs)]
    m.sfxentries = list(entries)
    return m


def emitter_entry(vertex: int, define: int = 0, kind: int = 0) -> Sfxentry:
    return Sfxentry(vertex, define, kind, bytes([0xFF]) * 128)


def with_emitter(g: Glb, name: str, at: tuple[float, float, float], extras: dict[str, Any] | None = None) -> Glb:
    node: dict[str, Any] = {"name": name, "translation": list(at)}
    if extras:
        node["extras"] = extras
    g.add("nodes", node)
    g.doc["scenes"][0]["nodes"].append(len(g.doc["nodes"]) - 1)
    return g


def emitter_cases() -> Iterator[Case]:
    one = effect_orig(emitter_entry(0))
    yield case(
        "gltf.emitter.none_node",
        "GLTF-S26",
        "an entry and no node: attached from the original's vertex",
        tri(),
        Ok({"numemitters": "1", "emitters": "re:^0:0:"}),
        orig=one,
    )
    yield case(
        "gltf.emitter.node_by_name",
        "GLTF-S25",
        "a node emitter_0 places entry 0 at its position (nearest vertex 1)",
        with_emitter(tri(), "emitter_0", (1.0, 0.0, 0.0)),
        Ok({"numemitters": "1", "emitters": "re:^0:0:1,"}),
        orig=one,
    )
    yield case(
        "gltf.emitter.node_by_extras",
        "GLTF-S25",
        "extras.kingpin.emitter names the entry",
        with_emitter(tri(), "marker", (0.0, 1.0, 0.0), {"kingpin": {"emitter": 0}}),
        Ok({"numemitters": "1", "emitters": "re:^0:0:2,"}),
        orig=one,
    )
    yield case(
        "gltf.emitter.node_not_integer",
        "GLTF-S25",
        "a non-integer emitter key",
        with_emitter(tri(), "marker", (0.0, 1.0, 0.0), {"kingpin": {"emitter": 0.5}}),
        Refuse(r"node 'marker': extras\.kingpin\.subobject / emitter must be a whole number"),
        orig=one,
    )
    yield case(
        "gltf.emitter.unknown_number",
        "GLTF-S29",
        "a node whose number the original lacks is ignored",
        with_emitter(tri(), "emitter_5", (1.0, 0.0, 0.0)),
        Ok({"numemitters": "1"}),
        orig=one,
    )
    yield case(
        "gltf.emitter.glb_only_none",
        "GLTF-S29",
        "an original with no entries has no emitters",
        with_emitter(tri(), "emitter_0", (1.0, 0.0, 0.0)),
        Ok({"numemitters": "0"}),
        orig=effect_orig(),
    )
    yield case(
        "gltf.emitter.kind1_dropped",
        "GLTF-S27",
        "a kind-1 entry needs three vertices: a triangle of 3 has them",
        tri(),
        Ok({"numemitters": "re:^[01]$"}),
        orig=effect_orig(emitter_entry(0, 0, 1)),
    )
    far = with_emitter(tri(), "emitter_0", (50.0, 0.0, 0.0))
    yield case(
        "gltf.emitter.far_warns",
        "GLTF-S28",
        "an attachment over 1 unit away prints a warning",
        far,
        Ok({"numemitters": "1", "diag": "-"}),
        orig=one,
    )


def mesh_with_object(n: int) -> Glb:
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["extras"] = {"kingpin": {"subobject": n}}
    return g


def fallback_cases() -> Iterator[Case]:
    # RM_GltfOrigin: a glTF-only model
    def origin_case(name: str, part: str, doc: str, g: Glb | bytes, want: Expect, **kw: Any) -> Case:  # noqa: ANN401
        return case(name, part, doc, g, want, loader="gltforigin", **kw)

    yield origin_case("gltf.origin.static", "GLTF-S36", "a static file gives one frame", tri(), Ok({"frames": "1"}))
    yield origin_case(
        "gltf.origin.image_missing",
        "GLTF-S40",
        "a glTF-only model whose base colour image file is not there still gets its original",
        image_in_slot(0, {"uri": "nothere.png", "name": "img"}),
        Ok({"frames": "1"}),
    )
    yield origin_case(
        "gltf.origin.targets",
        "GLTF-S36",
        "the largest target count of the primitives",
        gltf.morphed(3),
        Ok({"frames": "3"}),
    )
    yield origin_case(
        "gltf.origin.skinned_default",
        "GLTF-S36",
        "floor (duration * 10 + 1e-4) + 1 of the first clip",
        sk(clip_seconds=1.0),
        Ok({"frames": "11"}),
    )
    yield origin_case(
        "gltf.origin.skinned_mapping",
        "GLTF-K36",
        "the largest first + count of the mapping",
        frames_text("range 0 20 bend 0 1"),
        Ok({"frames": "20"}),
    )
    yield origin_case(
        "gltf.origin.1024", "GLTF-S36", "102.3 s gives 1024 frames", sk(clip_seconds=102.3), Ok({"frames": "1024"})
    )
    yield origin_case(
        "gltf.origin.1025",
        "GLTF-S36",
        "102.4 s gives 1025 frames",
        sk(clip_seconds=102.4),
        Refuse(r"the animation is 102\.4 s long: more than 1024 frames"),
    )
    yield origin_case(
        "gltf.origin.no_mesh",
        "GLTF-S36",
        "no mesh node",
        with_doc(tri(), nodes=[{"name": "n"}]),
        refuse("no mesh in the file"),
    )
    yield origin_case(
        "gltf.origin.objects",
        "GLTF-S36",
        "the sub-objects: the largest number plus 1",
        mesh_with_object(3),
        Ok({"objects": "4"}),
    )


# ---- the model registered by the engine: lookup, priority, fallback (tables S31 to S37) ----


def registered(
    name: str,
    part: str,
    doc: str,
    replacement: Glb | bytes | None,
    want: Expect,
    *,
    ext: str = "glb",
    orig: alias.Alias | None = None,
    cvars: Mapping[str, str] | None = None,
    files: Mapping[str, bytes] | None = None,
) -> Case:
    """the original model (the case's file) registered as the client does it, with a replacement file beside it"""
    m = orig or alias.minimal()
    extras: dict[str, bytes] = {}
    if replacement is not None:
        extras[ext] = replacement if isinstance(replacement, bytes) else replacement.glb()
    return Case(
        name,
        part,
        doc,
        m.build(),
        want,
        "n/a",
        loader="model",
        folder="models/gen",
        ext="mdx" if m.mdx else "md2",
        extras=extras,
        files=dict(files or {}),
        cvars=dict(cvars or {}),
    )


def lookup_cases() -> Iterator[Case]:
    orig = {"numposeverts": "3"}
    replaced = {"numposeverts": "4"}
    yield registered(
        "gltf.lookup.original_only",
        "GLTF-S33",
        "no replacement beside the model: the original",
        None,
        Ok(orig, derive=False),
    )
    yield registered(
        "gltf.lookup.glb_replaces", "GLTF-S33", "a .glb beside the model replaces it", sk(), Ok(replaced, derive=False)
    )
    yield registered(
        "gltf.lookup.glb_text_form_by_content",
        "GLTF-S35",
        "a binary file named .gltf is read by its magic",
        sk(),
        Ok(replaced, derive=False),
        ext="gltf",
    )
    yield registered(
        "gltf.lookup.r_gltf_0",
        "GLTF-S34",
        "r_gltf 0: the .glb is not a candidate",
        sk(),
        Ok(orig, derive=False),
        cvars={"r_gltf": "0"},
    )
    yield registered(
        "gltf.lookup.rejected_falls_back",
        "GLTF-S31",
        "a refused replacement: the original loads and the console says why",
        gltf.container(b"{not json"),
        Ok(
            {
                **orig,
                "console": "re:^Mod_ForName.*replacement.*rejected.*glTF.*parse.*invalid.*JSON.*using.*the.*original",
            },
            derive=False,
        ),
    )
    g = sk()
    g.doc["extensionsRequired"] = ["KHR_materials_clearcoat"]
    yield registered(
        "gltf.lookup.rejected_extension",
        "GLTF-S31",
        "a required extension we do not read: the original",
        g,
        Ok({**orig, "console": "re:KHR_materials_clearcoat"}, derive=False),
    )
    yield registered(
        "gltf.lookup.skinned_needs_frames",
        "GLTF-S31",
        "a mapping that does not fit: the original",
        sk(clip_seconds=0.01),
        Ok(orig, derive=False),
        orig=alias.minimal(frames=2),
    )


# ---- the remaining rows that have a case ----


def more_cases() -> Iterator[Case]:  # noqa: PLR0915
    one = effect_orig(emitter_entry(0))
    # the emitter_frames syntax and where it may stand (rows C41 and C42)
    for label, value, ok in (
        ("numbers", "0 0", True),
        ("range", "0-0", True),
        ("all", "all", True),
        ("all_and_more", "all 4", False),
        ("backwards", "5-4", False),
        ("comma", "4,5", False),
        ("negative", "-1", False),
        ("open_range", "3-", False),
        ("blank", "  ", False),
        ("too_long", "0 " * 130, False),
        ("frame_1024", "1024", False),
    ):
        g = with_emitter(tri(), "emitter_0", (1.0, 0.0, 0.0), {"kingpin": {"emitter_frames": value}})
        want: Expect = Ok({"numemitters": "1"}) if ok else Refuse(r"emitter_frames")
        yield case(f"gltf.emitter_frames.{label}", "GLTF-C41", f"emitter_frames = {value[:12]!r}", g, want, orig=one)
    g = tri(extras={"kingpin": {"emitter_frames": "0"}})
    yield case(
        "gltf.emitter_frames.on_mesh_node",
        "GLTF-C42",
        "emitter_frames on a mesh node",
        g,
        Refuse(r"emitter_frames"),
        orig=one,
    )
    g = with_emitter(tri(), "emitter_3", (1.0, 0.0, 0.0), {"kingpin": {"emitter_frames": "0"}})
    yield case(
        "gltf.emitter_frames.entry_missing",
        "GLTF-C42",
        "an entry the original lacks",
        g,
        Refuse(r"emitter_frames"),
        orig=one,
    )
    # percent-decoding and leading slash in a buffer path
    for label, uri in (
        ("space", "a%20b.bin"),
        ("slash", "sub%2fb.bin"),
        ("unknown_escape", "a%zzb.bin"),
        ("nul", "a%00b.bin"),
    ):
        name = f"gltf.path.percent_{label}"
        data, _ = text_form(tri(), name, uri)
        yield case(name, "GLTF-C17", f"a buffer uri {uri!r}", data, Refuse(r"glTF buffers: .*not found"), ext="gltf")
    name = "gltf.path.percent_found"
    data, files = text_form(tri(), name, slug(name) + "%20b.bin")
    yield case(
        name,
        "GLTF-C17",
        "a %20 is decoded once: the file with a space is read",
        data,
        built(),
        ext="gltf",
        files={f"models/gen/{slug(name)} b.bin": next(iter(files.values()))},
    )
    name = "gltf.path.leading_slash_found"
    data, files = text_form(tri(), name, "/" + slug(name) + ".bin")
    yield case(
        name,
        "GLTF-C16",
        "a leading / is joined to the folder, not refused",
        data,
        built(),
        ext="gltf",
        files={f"models/gen/{slug(name)}.bin": next(iter(files.values()))},
    )
    # images the loader cannot use
    for label, uri in (("tiny", "data:image/png;base64,AAAA"),):
        g = tri()
        g.doc["images"] = [{"uri": uri}]
        g.doc["textures"] = [{"source": 0}]
        g.doc["materials"] = [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}]
        g.doc["meshes"][0]["primitives"][0]["material"] = 0
        yield case(
            f"gltf.image.unusable_{label}",
            "GLTF-C48",
            "an image of 3 bytes is dropped with no line",
            g,
            built(nummaterials="1"),
        )
    # Draco
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["extensions"] = {
        "KHR_draco_mesh_compression": {"bufferView": 0, "attributes": {"POSITION": 0}}
    }
    g.doc["extensionsUsed"] = ["KHR_draco_mesh_compression"]
    yield case(
        "gltf.mesh.draco", "GLTF-S06", "a Draco primitive", g, Refuse(r"Draco compression is not supported|glTF")
    )
    # sub-objects of several primitives
    g = tri()
    g.doc["meshes"][0]["primitives"] = [
        dict(g.doc["meshes"][0]["primitives"][0], extras={"kingpin": {"subobject": k}}) for k in (0, 0, 1)
    ]
    yield case(
        "gltf.subobject.merge_runs",
        "GLTF-S16",
        "consecutive primitives of one object merge into a mesh",
        g,
        Ok({"nummeshes": "2", "numtris": "3"}),
        orig=alias.minimal(mdx=True, objects=2),
    )
    g = tri()
    g.doc["meshes"][0]["primitives"] = [
        dict(g.doc["meshes"][0]["primitives"][0], extras={"kingpin": {"subobject": k}}) for k in (0, 1, 0)
    ]
    yield case(
        "gltf.subobject.interleaved",
        "GLTF-S16",
        "an object that comes again starts a new mesh",
        g,
        Ok({"nummeshes": "3", "numtris": "3"}),
        orig=alias.minimal(mdx=True, objects=2),
    )
    yield case(
        "gltf.subobject.31_with_two",
        "GLTF-S16",
        "31 is accepted with an original of two objects",
        mesh_with_object(31),
        built(meshes="31:0:3:0"),
        orig=alias.minimal(mdx=True, objects=2),
    )
    # the file as the model
    yield _glb_model()
    # limits of the skinned loader
    big = [(float(i % 100), float(i // 100), 0.0) for i in range(32768)]
    g = sk()
    sk_attr(g, "POSITION", big, typ="VEC3")
    sk_attr(g, "NORMAL", [(0.0, 0.0, 1.0)] * 32768, typ="VEC3")
    sk_attr(g, "TEXCOORD_0", [(0.0, 0.0)] * 32768, typ="VEC2")
    sk_attr(g, "JOINTS_0", [(0, 0, 0, 0)] * 32768, gltf.UBYTE, "VEC4")
    sk_attr(g, "WEIGHTS_0", [(1.0, 0.0, 0.0, 0.0)] * 32768, typ="VEC4")
    yield case("gltf.skin.vertices_32768", "GLTF-K15", "32768 vertices", g, skel(numposeverts="32768"))
    g2 = sk()
    sk_attr(g2, "POSITION", [*big, (0.0, 0.0, 0.0)], typ="VEC3")
    sk_attr(g2, "NORMAL", [(0.0, 0.0, 1.0)] * 32769, typ="VEC3")
    sk_attr(g2, "TEXCOORD_0", [(0.0, 0.0)] * 32769, typ="VEC2")
    sk_attr(g2, "JOINTS_0", [(0, 0, 0, 0)] * 32769, gltf.UBYTE, "VEC4")
    sk_attr(g2, "WEIGHTS_0", [(1.0, 0.0, 0.0, 0.0)] * 32769, typ="VEC4")
    yield case(
        "gltf.skin.vertices_32769", "GLTF-K15", "32769 vertices", g2, Refuse(r"too many vertices \(limit 32768\)")
    )
    # a deep non-joint chain between joints
    for depth, label, deep_ok in ((10, "10", True), (63, "63", True), (70, "70", False)):
        g = sk(joints=2)
        _insert_chain(g, depth)
        yield case(
            f"gltf.skin.chain_{label}",
            "GLTF-K19",
            f"{depth} non-joint nodes between the joints",
            g,
            skel() if deep_ok else Refuse(r"joint 1: node hierarchy too deep"),
        )
    g = sk()
    g.doc["nodes"][0]["scale"] = [5.0, 5.0, 5.0]
    g.doc["nodes"][0]["translation"] = [9.0, 9.0, 9.0]
    yield case(
        "gltf.skin.node_transform_ignored",
        "GLTF-K20",
        "the transform of a skinned mesh node is ignored",
        g,
        skel(pos0=sk_pos0()),
    )
    yield case(
        "gltf.skin.reference", "GLTF-K20", "the same skinned strip without a transform", sk(), skel(pos0=sk_pos0())
    )
    # a triangle whose three vertices use 12 different joints needs a palette of 12
    g = sk_attr(sk(joints=12), "JOINTS_0", [(0, 1, 2, 3), (4, 5, 6, 7), (8, 9, 10, 11), (0, 1, 2, 3)], gltf.UBYTE)
    sk_attr(g, "WEIGHTS_0", [(0.25, 0.25, 0.25, 0.25)] * 4)
    yield case(
        "gltf.skin.palette_triangle_12_in_8",
        "GLTF-K34",
        "a triangle with 12 different joints, a palette of 8",
        g,
        Refuse(r"primitive 0: triangle 0 uses 12 joints, but a palette holds 8"),
        args={"palette": "8"},
    )
    yield case(
        "gltf.skin.palette_triangle_12_in_12",
        "GLTF-K34",
        "the same triangle, a palette of 12",
        g,
        skel(joints="12", palettes="1"),
        args={"palette": "12"},
    )
    g = sk(joints=150)
    yield case(
        "gltf.skin.palettes_chain_150",
        "GLTF-K34",
        "150 joints split into palettes (each triangle uses one)",
        g,
        skel(joints="150", palettes="re:^[1-9]\\d*$"),
    )


def sk_pos0() -> str:
    """the first strip vertices in Quake axes, as the report prints them"""
    return "re:^0:-?0:0;1:-?0:0;0:-?0:1;1:-?0:1$"


def _insert_chain(g: Glb, depth: int) -> None:
    """depth plain nodes between joint 0 and joint 1 (the second joint hangs below the last of them)"""
    nodes = g.doc["nodes"]
    first = len(nodes)
    for k in range(depth):
        n: dict[str, Any] = {"name": f"plain{k}"}
        if k + 1 < depth:
            n["children"] = [first + k + 1]
        else:
            n["children"] = [2]
        nodes.append(n)
    nodes[1]["children"] = [first]


def _glb_model() -> Case:
    return Case(
        "gltf.model.glb_by_name",
        "GLTF-S37",
        "a model asked for by a .glb name loads the file",
        sk().glb(),
        Ok({"numposeverts": "4"}, derive=False),
        "n/a",
        loader="model",
        folder="models/gen",
        ext="glb",
    )


def extra_part_cases() -> Iterator[Case]:
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_0"] = g.accessor(
        [(0, 0), (65535, 0), (0, 65535)], gltf.USHORT, "VEC2", normalized=True
    )
    yield case("gltf.types.texcoord_u16_normalized", "GLTF-C27", "a normalised unsigned short TEXCOORD_0", g, built())
    g = tri()
    g.doc["meshes"][0]["primitives"][0]["attributes"]["POSITION"] = g.accessor(
        [(0, 0, 0), (100, 0, 0), (0, 100, 0)], gltf.SHORT, "VEC3"
    )
    yield case(
        "gltf.types.position_short",
        "GLTF-C27",
        "SHORT positions that are not normalised are read as values",
        g,
        built(pos0="re:^0:-?0:0;100:-?0:0;0:-?0:100$"),
    )
    g = tri()
    g.doc["extensionsRequired"] = ["KHR_materials_clearcoat"]
    c = case(
        "gltf.origin.required_extension_passes",
        "GLTF-C51",
        "RM_GltfOrigin does not check required extensions",
        g,
        Ok({"frames": "1"}),
        loader="gltforigin",
    )
    yield c
    yield case(
        "gltf.origin.bad_json",
        "GLTF-C51",
        "RM_GltfOrigin: the shorter parse text",
        gltf.container(b"{not json"),
        Refuse(r"glTF parse: invalid JSON"),
        loader="gltforigin",
    )


def cases() -> Iterator[Case]:
    yield from container_cases()
    yield from external_cases()
    yield from check_cases()
    yield from static_cases()
    yield from skinned_cases()
    yield from mapping_cases()
    yield from emitter_cases()
    yield from fallback_cases()
    yield from lookup_cases()
    yield from more_cases()
    yield from extra_part_cases()
