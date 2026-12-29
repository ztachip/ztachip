# SPDX-License-Identifier: Apache-2.0
"""Exercise the SmolVLM2 converter offline using small deterministic arrays."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
import numpy as np

import generate_zuf as g
import upgrade_zuf
import zuf


class SmolTest(unittest.TestCase):
    def test_layout(self):
        # Use nonconstant data and multiple input and output groups. The
        # one-block case would hide an incorrect transpose of the scales.
        for fmt, size in ((0, 512), (1, 1024)):
            raw = np.arange(size, dtype=np.uint8).tobytes()
            packed = g.reorder_values(raw, 16, 64, fmt, 8, 8)
            self.assertNotEqual(packed, raw)
            self.assertEqual(g.restore_values(packed, 16, 64, fmt, 8, 8), raw)
        scales = np.arange(32, dtype='<u2').tobytes()
        self.assertEqual(g.restore_scales(g.reorder_scales(scales, 16, 64), 16, 64), scales)

    def test_subnormals(self):
        values = [0, 1, 1023, 1024, 0x8001, 0x8400]
        self.assertEqual(g.flush_half(values, False).tolist(), [0, 0, 0, 1024, 0, 0x8400])
        self.assertEqual(g.flush_half(values, True).tolist(), values)
        with self.assertRaises(ValueError):
            g.flush_half([0x7c00], False)

    def test_decoder_blocks(self):
        pairs = np.tile([1.0, -1.0], (8, 16)).astype('f')
        q, scales = g.quantize_text(pairs, 4)
        self.assertEqual(len(scales), 8)
        self.assertEqual(q.size, 128)
        self.assertTrue(np.all(q == 0x97))
        q, scales = g.quantize_text(pairs*1e-9, 8)
        self.assertFalse(np.any(scales))
        self.assertFalse(np.any(q))

    def test_layout_identity(self):
        with TemporaryDirectory() as tmp:
            for target, marker in [('sim_pc', [0, 1, 1, 32]), ('zta', [1, 8, 8, 32])]:
                path = Path(tmp)/target
                with g.SmolWriter(path, 'text', target=target) as z:
                    z.marker()
                    z.matrix('test', np.ones((8, 32), dtype='f'), 8)
                data, entries = zuf.read(path, 'SmolVLM2', 'text')
                self.assertEqual(np.frombuffer(entries[g.MARKER].payload(data), '<u4').tolist(), marker)
                with self.assertRaises(ValueError):
                    zuf.read(path, 'SmolVLM2', 'vision')
                with self.assertRaises(ValueError):
                    upgrade_zuf.upgrade(path, Path(tmp)/'renamed')


if __name__ == '__main__':
    unittest.main()
