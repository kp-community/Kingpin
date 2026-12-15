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
"""gltf.py: glTF 2.0 files for the loader cases, written from Python dicts and struct (no glTF library): a Glb builder
that keeps the document as a dict (a case changes it before it writes the file) and its binary buffer, the binary
container (a JSON chunk and a BIN chunk) and the text form (a .gltf with its .bin), and small models to start from: a
triangle, a triangle with morph targets, a skinned strip with an animation."""

import json
import struct
from collections.abc import Sequence
from typing import Any

BYTE, UBYTE, SHORT, USHORT, UINT, FLOAT = 5120, 5121, 5122, 5123, 5125, 5126
COMPONENTS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
SIZES = {BYTE: 1, UBYTE: 1, SHORT: 2, USHORT: 2, UINT: 4, FLOAT: 4}
FORMATS = {BYTE: "b", UBYTE: "B", SHORT: "h", USHORT: "H", UINT: "I", FLOAT: "f"}
ARRAY_BUFFER, ELEMENT_ARRAY_BUFFER = 34962, 34963
MAGIC, VERSION = 0x46546C67, 2
JSON_CHUNK, BIN_CHUNK = 0x4E4F534A, 0x004E4942

Values = Sequence[Any]


def pack(values: Values, comp: int = FLOAT, typ: str = "VEC3") -> bytes:
    """the values (tuples of the type's size, or numbers for SCALAR) as the accessor's bytes, tightly packed"""
    n = COMPONENTS[typ]
    flat: list[float] = []
    for v in values:
        flat += list(v) if n > 1 else [v]
    return struct.pack("<" + FORMATS[comp] * len(flat), *flat)


class Glb:
    """a glTF document (doc, a dict a case may change) and its binary buffer; every add_* returns the index"""

    def __init__(self) -> None:
        self.blob = bytearray()
        self.doc: dict[str, Any] = {"asset": {"version": "2.0"}}

    # ---- buffers ----
    def view(self, data: bytes, *, target: int | None = None, stride: int | None = None) -> int:
        while len(self.blob) % 4:
            self.blob.append(0)
        view: dict[str, Any] = {"buffer": 0, "byteOffset": len(self.blob), "byteLength": len(data)}
        if target:
            view["target"] = target
        if stride:
            view["byteStride"] = stride
        self.blob += data
        return self.add("bufferViews", view)

    def accessor(
        self,
        values: Values,
        comp: int = FLOAT,
        typ: str = "VEC3",
        *,
        target: int | None = None,
        normalized: bool = False,
        minmax: bool = False,
    ) -> int:
        """the values in a view of their own and an accessor on it"""
        data = pack(values, comp, typ)
        acc: dict[str, Any] = {
            "bufferView": self.view(data, target=target),
            "componentType": comp,
            "count": len(values),
            "type": typ,
        }
        if normalized:
            acc["normalized"] = True
        if minmax and values:
            cols = list(zip(*values, strict=True)) if COMPONENTS[typ] > 1 else [list(values)]
            acc["min"] = [min(c) for c in cols]
            acc["max"] = [max(c) for c in cols]
        return self.add("accessors", acc)

    def add(self, key: str, item: Any) -> int:  # noqa: ANN401
        lst = self.doc.setdefault(key, [])
        lst.append(item)
        return len(lst) - 1

    # ---- the files ----
    def finish(self) -> dict[str, Any]:
        """the document with its buffer entry (a buffer of the binary's length, no uri)"""
        doc: dict[str, Any] = json.loads(json.dumps(self.doc))
        if self.blob:
            while len(self.blob) % 4:
                self.blob.append(0)
            doc["buffers"] = doc.get("buffers") or [{"byteLength": len(self.blob)}]
        return doc

    def glb(self, *, doc: dict[str, Any] | None = None, blob: bytes | None = None) -> bytes:
        """the binary container: header, a JSON chunk padded with spaces, a BIN chunk padded with zeros"""
        text = json.dumps(self.finish() if doc is None else doc, separators=(",", ":")).encode()
        text += b" " * (-len(text) % 4)
        data = bytes(self.blob) if blob is None else blob
        data += bytes(-len(data) % 4)
        body = struct.pack("<II", len(text), JSON_CHUNK) + text
        if data:
            body += struct.pack("<II", len(data), BIN_CHUNK) + data
        return struct.pack("<III", MAGIC, VERSION, 12 + len(body)) + body

    def gltf(self, bin_name: str = "buf.bin") -> tuple[bytes, bytes]:
        """the text form: the JSON (the buffer names bin_name) and the .bin"""
        doc = self.finish()
        if "buffers" in doc:
            doc["buffers"] = [{"uri": bin_name, "byteLength": len(self.blob)}]
        return json.dumps(doc).encode(), bytes(self.blob)


def container(
    json_bytes: bytes, bin_bytes: bytes | None = None, *, version: int = VERSION, length: int | None = None
) -> bytes:
    """a GLB from the two chunks' bytes as given (no padding, no checks), for the damaged-container cases"""
    body = struct.pack("<II", len(json_bytes), JSON_CHUNK) + json_bytes
    if bin_bytes is not None:
        body += struct.pack("<II", len(bin_bytes), BIN_CHUNK) + bin_bytes
    total = 12 + len(body) if length is None else length
    return struct.pack("<III", MAGIC, version, total) + body


# ---- models ----

POSITIONS = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]
NORMALS = [(0.0, 0.0, 1.0)] * 3
UVS = [(0.0, 0.0), (1.0, 0.0), (0.0, 1.0)]


def triangle(*, name: str = "tri", uv: bool = True, indices: bool = True, extras: dict[str, Any] | None = None) -> Glb:
    """one mesh node with one triangle (POSITION, NORMAL, TEXCOORD_0, indices 0 1 2)"""
    g = Glb()
    attrs = {
        "POSITION": g.accessor(POSITIONS, minmax=True, target=ARRAY_BUFFER),
        "NORMAL": g.accessor(NORMALS, target=ARRAY_BUFFER),
    }
    if uv:
        attrs["TEXCOORD_0"] = g.accessor(UVS, typ="VEC2", target=ARRAY_BUFFER)
    prim: dict[str, Any] = {"attributes": attrs}
    if indices:
        prim["indices"] = g.accessor([0, 1, 2], USHORT, "SCALAR", target=ELEMENT_ARRAY_BUFFER)
    mesh = g.add("meshes", {"primitives": [prim]})
    node: dict[str, Any] = {"mesh": mesh, "name": name}
    if extras:
        node["extras"] = extras
    g.add("nodes", node)
    g.doc["scenes"] = [{"nodes": [0]}]
    g.doc["scene"] = 0
    return g


def morphed(frames: int, *, name: str = "tri") -> Glb:
    """the triangle with one morph target a frame (each moves the first vertex up by its number)"""
    g = triangle(name=name)
    prim = g.doc["meshes"][0]["primitives"][0]
    prim["targets"] = [
        {
            "POSITION": g.accessor([(0.0, 0.0, float(k)), (0.0, 0.0, 0.0), (0.0, 0.0, 0.0)], target=ARRAY_BUFFER),
            "NORMAL": g.accessor([(0.0, 0.0, 0.0)] * 3, target=ARRAY_BUFFER),
        }
        for k in range(frames)
    ]
    g.doc["meshes"][0]["weights"] = [0.0] * frames
    return g


def one_hot_animation(g: Glb, frames: int, node: int = 0) -> None:
    """a weights animation that makes target k at time k * 0.1 (so the loader reads it as one target a frame)"""
    times = [k * 0.1 for k in range(frames)]
    weights: list[float] = []
    for k in range(frames):
        weights += [1.0 if j == k else 0.0 for j in range(frames)]
    sampler = {
        "input": g.accessor(times, FLOAT, "SCALAR"),
        "output": g.accessor(weights, FLOAT, "SCALAR"),
        "interpolation": "STEP",
    }
    g.add(
        "animations", {"samplers": [sampler], "channels": [{"sampler": 0, "target": {"node": node, "path": "weights"}}]}
    )


def skinned(*, joints: int = 2, name: str = "bar", clip_seconds: float = 1.0) -> Glb:
    """a strip of two triangles over four vertices, skinned to a chain of joints, with an IBM accessor and one clip that
    turns the last joint (rotation keys at 0 and clip_seconds)"""
    g = Glb()
    pos = [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (1.0, 1.0, 0.0)]
    jt = [(0, 0, 0, 0), (0, 0, 0, 0), (min(1, joints - 1), 0, 0, 0), (min(1, joints - 1), 0, 0, 0)]
    wt = [(1.0, 0.0, 0.0, 0.0)] * 4
    attrs = {
        "POSITION": g.accessor(pos, target=ARRAY_BUFFER),
        "NORMAL": g.accessor([(0.0, 0.0, 1.0)] * 4, target=ARRAY_BUFFER),
        "TEXCOORD_0": g.accessor([(0.0, 0.0), (1.0, 0.0), (0.0, 1.0), (1.0, 1.0)], typ="VEC2", target=ARRAY_BUFFER),
        "JOINTS_0": g.accessor(jt, UBYTE, "VEC4", target=ARRAY_BUFFER),
        "WEIGHTS_0": g.accessor(wt, FLOAT, "VEC4", target=ARRAY_BUFFER),
    }
    prim = {
        "attributes": attrs,
        "indices": g.accessor([0, 1, 2, 2, 1, 3], USHORT, "SCALAR", target=ELEMENT_ARRAY_BUFFER),
    }
    mesh = g.add("meshes", {"primitives": [prim]})
    # the joints: node 0 is the mesh node, nodes 1.. the chain (each a child of the one before)
    g.add("nodes", {"mesh": mesh, "skin": 0, "name": name})
    for j in range(joints):
        node: dict[str, Any] = {"name": f"j{j}", "translation": [0.0, 0.0, 0.5 if j else 0.0]}
        if j + 1 < joints:
            node["children"] = [j + 2]
        g.add("nodes", node)
    ibm = [
        (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, -0.5 if j else 0.0, 1.0)
        for j in range(joints)
    ]
    g.add(
        "skins",
        {"joints": list(range(1, joints + 1)), "inverseBindMatrices": g.accessor(ibm, FLOAT, "MAT4"), "skeleton": 1},
    )
    times = g.accessor([0.0, clip_seconds], FLOAT, "SCALAR")
    quats = g.accessor([(0.0, 0.0, 0.0, 1.0), (0.0, 0.3826834, 0.0, 0.9238795)], FLOAT, "VEC4")
    g.add(
        "animations",
        {
            "name": "bend",
            "samplers": [{"input": times, "output": quats, "interpolation": "LINEAR"}],
            "channels": [{"sampler": 0, "target": {"node": joints, "path": "rotation"}}],
        },
    )
    g.doc["scenes"] = [{"nodes": [0, 1]}]
    g.doc["scene"] = 0
    return g
