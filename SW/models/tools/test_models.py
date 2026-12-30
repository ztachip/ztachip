# SPDX-License-Identifier: Apache-2.0
"""Exercise model discovery and deployment without downloads or a toolchain."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


class ModelTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.models = Path(tmp.name) / 'SW/models'
        self.tftp = Path(tmp.name) / 'shared folder'
        self.embedded = self.models.parent / 'fs/models'
        source = Path(__file__).resolve().parents[1]
        for name in ('alpha', 'NewNet', 'tools', 'tool'):
            folder = self.models / name
            folder.mkdir(parents=True)
            (folder / 'Makefile').write_text(
                'OUT_DIR ?= generated\n'
                'default:\n'
                '\t@test -n "$(OUT_DIR)"\n'
                '\t@mkdir -p generated\n'
                f'\t@echo $(MODEL) > generated/{name.upper()}.ZUF\n'
                f'\t@echo pc > generated/{name.upper()}_PC.ZUF\n')
        for path in ('Makefile', 'tools/deploy.py'):
            shutil.copyfile(source / path, self.models / path)

    def make(self, *args, fail=False):
        result = subprocess.run(['make', '--no-print-directory', *args],
                                cwd=self.models, text=True, capture_output=True,
                                env={k: v for k, v in os.environ.items()
                                     if k not in ('TFTP_DIR', 'OUT_DIR', 'MAKEFLAGS', 'MODEL')})
        self.assertEqual(result.returncode != 0, fail, result.stdout + result.stderr)

    def test_one_model_and_literal_names(self):
        self.make('MODEL=NewNet')
        self.assertFalse((self.models / 'alpha/generated').exists())
        for name in ('newnet', 'tools', 'tool', '%', '../alpha', 'alpha NewNet'):
            self.make('build', 'MODEL=' + name, fail=True)
        self.make('tftp', 'MODEL=NewNet', fail=True)
        self.make('embed', 'MODEL=NewNet')
        self.assertEqual([p.name for p in self.embedded.iterdir()], ['NEWNET.ZUF'])

    def test_all_and_shared_folder(self):
        self.make('-j2', 'build', 'tftp', 'MODEL=all', f'TFTP_DIR={self.tftp}')
        self.make('embed', 'MODEL=all')
        for name in ('tools', 'tool'):
            self.assertFalse((self.models / name / 'generated').exists())
        for folder in self.tftp, self.embedded:
            self.assertEqual({p.name: p.read_text().strip() for p in folder.iterdir()},
                             {'ALPHA.ZUF': 'alpha', 'NEWNET.ZUF': 'NewNet'})
        (self.tftp / 'ALPHA.ZUF').write_text('keep')
        self.make('tftp', 'MODEL=NewNet', f'TFTP_DIR={self.tftp}')
        self.assertEqual((self.tftp / 'ALPHA.ZUF').read_text(), 'keep')

    def test_only_explicitly_staged_models_can_be_embedded(self):
        self.make('MODEL=NewNet')
        self.make('embed', 'MODEL=NewNet')
        # An old detector beside the font and camera assets must stay out of
        # both the default application and builds that opt into other models.
        sw = self.models.parent
        (sw/'fs/YOLOV10.ZUF').write_bytes(b'old detector')
        generator = Path(__file__).resolve().parents[2]/'fs/embed.py'
        table = sw/'model_files.h'
        for mode in ('yes', 'no'):
            subprocess.run([sys.executable, generator, table, '--models', mode], cwd=sw, check=True)
            entries = table.read_text()
            self.assertNotIn('YOLOV10.ZUF', entries)
            self.assertEqual('NEWNET.ZUF' in entries, mode == 'yes')

    def test_preflight(self):
        self.make('MODEL=NewNet')
        self.make('embed', 'MODEL=all', fail=True)
        self.make('MODEL=alpha')
        folder = self.models / 'alpha/generated'
        (folder / 'ALPHA.ZUF').write_bytes(b'')
        self.make('embed', 'MODEL=all', fail=True)
        self.make('MODEL=alpha')
        # Two folders can map to the same ID on a case-sensitive system.
        if not (self.models / 'ALPHA').exists():
            shutil.copytree(self.models / 'alpha', self.models / 'ALPHA')
            self.make('embed', 'MODEL=all', fail=True)
        self.assertFalse(self.embedded.exists())


if __name__ == '__main__':
    unittest.main()
