# SPDX-License-Identifier: Apache-2.0
"""Small offline fixtures. Run python3 -m unittest discover -s tools/zuf -v."""
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

import zuf


class ContainerTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        self.path = self.folder / 'model.ZUF'
        with zuf.ZUF(self.path, 'YOLOv10', 'detection') as z:
            z.u32('schema', 3)
            z.strings('classes', ['cat', 'dog'])
            self.offset = z.blob('weights', bytes(range(256))*2, alignment=4096)
        self.data = self.path.read_bytes()

    def test_named_views(self):
        data, index = zuf.read(self.path, 'YOLOv10', 'detection')
        self.assertEqual(self.offset % 4096, 0)
        self.assertEqual(index['weights'].offset, self.offset)
        self.assertIs(index['weights'].payload(data).obj, data)
        self.assertTrue(all(e.offset % 16 == 0 for e in index.values()))
        self.assertEqual(index['classes'].count, 2)
        for model, part in [('SmolVLM2', 'text'), ('YOLOv10', 'vision'), ('yolov10', 'detection')]:
            with self.assertRaises(ValueError):
                zuf.read(self.path, model, part)

    def test_migration_only(self):
        legacy = zuf.header(45) + bytes(1)
        with self.assertRaises(ValueError):
            zuf.index_zuf(legacy)
        self.assertEqual(zuf.index_zuf(legacy, allow_legacy=True), {})

    def test_corruption(self):
        # Exercise the magic, size, version, reserved bytes, type, record length,
        # string count, gap, array count and EOF independently.
        fields = [0, 10, 24, 32, 44, 45, self.data.index(b'classes')+8,
                  self.data.index(b'classes')+12, self.data.rindex(b'weights')+8, len(self.data)-1]
        for pos in fields:
            bad = bytearray(self.data)
            bad[pos] ^= 0x80
            with self.subTest(offset=pos), self.assertRaises(ValueError):
                zuf.index_zuf(bad)
        with self.assertRaises(ValueError):
            zuf.index_zuf(self.data[:-1])

    def test_exclusive_create_and_cleanup(self):
        with self.assertRaises(FileExistsError):
            zuf.ZUF(self.path, 'Fixture', 'test')
        self.assertEqual(self.path.read_bytes(), self.data)
        new = self.folder / 'fail.ZUF'
        for name in ('', ' ', 'x'*64, 'a\0b', 'a\tb'):
            with self.assertRaises(ValueError):
                zuf.ZUF(new, name, 'test')
        with self.assertRaises(ValueError):
            with zuf.ZUF(new, 'Fixture', 'test') as z:
                z.string('model.name', 'wrong')
        self.assertFalse(new.exists())

    def test_types_and_alignment(self):
        new = self.folder / 'types.ZUF'
        with zuf.ZUF(new, 'A'*63, 'B'*63) as z:
            for power in range(4, 13):
                alignment = 1 << power
                self.assertEqual(z.blob(str(power), bytes(power), alignment=alignment) % alignment, 0)
            z.item(zuf.FLOAT, 'gain', 1, struct.pack('<f', 0.25))
            z.item(zuf.BFLOAT, 'bf16', 1, bytes(2))
            z.item(zuf.FP16, 'fp16', 1, bytes(2))
            with self.assertRaises(ValueError):
                z.item(zuf.FLOAT, 'bad', 3, b'xx')
        data, entries = zuf.read(new, 'A'*63, 'B'*63)
        self.assertLessEqual(entries['model.component'].offset+64, 256)

    @unittest.skipUnless(shutil.which('c++'), 'host C++ compiler unavailable')
    def test_cpp(self):
        root = Path(__file__).resolve().parents[2]
        output, exe = self.folder / 'cpp.ZUF', self.folder / 'test'
        old, bad = self.folder / 'old.ZUF', self.folder / 'bad.ZUF'
        old.write_bytes(zuf.header(45)+bytes(1))
        corrupt = bytearray(self.data)
        corrupt[-1] = 1
        bad.write_bytes(corrupt)
        subprocess.run(['c++', '-std=c++17', '-DZTA_SIM=1', '-DZTA_EMBEDDED_MODELS', '-ISW', 'tools/zuf/roundtrip.cpp',
                        'SW/base/zuf.cpp', '-o', exe], cwd=root, check=True)
        subprocess.run([exe, self.path, old, bad, output], check=True, stdout=subprocess.PIPE)
        other = self.folder / 'python.ZUF'
        with zuf.ZUF(other, 'Fixture', 'test') as z:
            z.ints('shape', [8, 2])
            z.blob('bytes', bytes([0, 128, 127, 255]))
        self.assertEqual(output.read_bytes(), other.read_bytes())


if __name__ == '__main__':
    unittest.main()
