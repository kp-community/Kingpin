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
"""test_bsp.py: the generator's trigger models (gen/bsp.py, two_rooms(triggers=, entities=)) read back from the file."""

import struct
import unittest

from gen.bsp import CONTENTS_SOLID, two_rooms

LUMP_ENTITIES, LUMP_NODES, LUMP_LEAFS, LUMP_MODELS = 0, 4, 8, 13
BOXES = (((16.0, 16.0, 0.0), (48.0, 48.0, 64.0)), ((300.0, 200.0, 8.0), (340.0, 240.0, 72.0)))
ENTITIES = '{\n"classname" "trigger_multiple"\n"targetname" "t1"\n"model" "*2"\n}\n'
ENTITIES += '{\n"classname" "trigger_once"\n"model" "*3"\n}\n'
MODEL = struct.Struct("<9fiii")
NODE_SIZE, LEAF_SIZE = 28, 28  # the records of the classic layout


def lump(data: bytes, k: int) -> bytes:
    offset, length = struct.unpack_from("<ii", data, 8 + 8 * k)
    return data[offset : offset + length]


def models(data: bytes) -> list[tuple[float, ...]]:
    raw = lump(data, LUMP_MODELS)
    return [MODEL.unpack_from(raw, i * MODEL.size) for i in range(len(raw) // MODEL.size)]


class TriggerTest(unittest.TestCase):
    def test_models(self) -> None:
        plain = models(two_rooms())
        data = two_rooms(triggers=BOXES, entities=ENTITIES)
        found = models(data)
        assert len(plain) == 2  # noqa: PLR2004
        assert len(found) == 4  # noqa: PLR2004
        assert found[:2] == plain  # the world and the door (*1) are as they were
        for (lo, hi), m in zip(BOXES, found[2:], strict=True):
            assert m[0:3] == lo
            assert m[3:6] == hi
            assert m[6:9] == (0, 0, 0)
            assert m[10:12] == (plain[1][10], 0)  # firstface is the world's face count; no faces

    def test_entities(self) -> None:
        text = lump(two_rooms(triggers=BOXES, entities=ENTITIES), LUMP_ENTITIES).rstrip(b"\0").decode()
        assert '"model" "*1"' in text
        assert '"model" "*2"' in text
        assert '"model" "*3"' in text
        assert '"targetname" "t1"' in text
        assert '"model" "*4"' not in text

    def test_nothing_solid(self) -> None:
        data = two_rooms(triggers=BOXES)
        leafs, nodes = lump(data, LUMP_LEAFS), lump(data, LUMP_NODES)
        heads = [m[9] for m in models(data)]
        assert len({int(h) for h in heads}) == len(heads)  # each model has a tree of its own
        for head in heads[2:]:
            contents: set[int] = set()
            todo = [int(head)]
            while todo:
                n = todo.pop()
                if n < 0:
                    contents.add(struct.unpack_from("<i", leafs, (-1 - n) * LEAF_SIZE)[0])
                else:
                    todo += struct.unpack_from("<2i", nodes, n * NODE_SIZE + 4)
            assert contents == {0}  # empty leaves only, never CONTENTS_SOLID
            assert CONTENTS_SOLID not in contents

    def test_refused(self) -> None:
        for box in (
            ((-8, 16, 0), (8, 32, 16)),  # outside, x
            ((16, 16, 0), (32, 32, 200)),  # outside, z
            ((200, 100, 0), (260, 120, 16)),  # overlaps the door
            ((248, 96, 100), (264, 160, 120)),  # over the door: x and y overlap
            ((32, 32, 0), (32, 48, 16)),  # empty
        ):
            with self.assertRaises(ValueError):
                two_rooms(triggers=[box])


if __name__ == "__main__":
    unittest.main()
