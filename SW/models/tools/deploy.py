# SPDX-License-Identifier: Apache-2.0
"""Copy selected models to the flat filename space used by the FPGA."""
import argparse
import os
from pathlib import Path
import re
import shutil
import tempfile

MODELS = Path(__file__).resolve().parents[1]
EMBEDDED = MODELS.parent / 'fs' / 'models'


def collect(models, *, embed=False):
    # Use exact names, never a *.ZUF glob. A folder may also contain a PC
    # layout, experiments or components left over from an older exporter.
    files = {}
    for model in models:
        folder = MODELS / model
        key = model.upper()
        if (not re.fullmatch(r'[A-Za-z0-9_-]{1,63}', model)
                or key.endswith('_PC') or model in ('tools', 'tool')
                or not (folder / 'Makefile').is_file()):
            raise ValueError(f'Invalid model folder: {model}')
        # Keep TFTP-only models out of the staging area. An explicit
        # request should explain the correct command. When deploying
        # all models, still stage the other eligible files.
        if embed and (folder / 'TFTP_ONLY').is_file():
            if len(models) == 1:
                raise ValueError(f'{key}.ZUF is served over TFTP. Use make -C SW/models '
                                 f'build tftp MODEL={model} TFTP_DIR=/path/to/tftp')
            print(f'Skipping {key}.ZUF (TFTP only)')
            continue
        if key in files:
            raise ValueError(f'Conflicting model IDs: {files[key].parent.parent.name} and {model}')
        generated = Path(os.environ.get('OUT_DIR') or folder / 'generated')
        src = generated / (key + '.ZUF')
        if not src.is_file() or not src.stat().st_size:
            raise ValueError(f'Missing or empty {src}. Run make MODEL={model} TARGET=fpga first.')
        files[key] = src
    return list(files.values())


def deploy(files, destination):
    destination.mkdir(parents=True, exist_ok=True)
    # Stage on the destination volume. A failed copy leaves the existing
    # weights intact and the server never sees a half-written file.
    with tempfile.TemporaryDirectory(dir=destination, prefix='.zta-') as temp:
        for src in files:
            target = destination / src.name
            if target.exists() and not target.is_file():
                raise ValueError(f'Expected a file: {target}')
            shutil.copyfile(src, Path(temp) / src.name)
        for src in files:
            target = destination / src.name
            (Path(temp) / src.name).replace(target)
            print(f'{src.name} -> {target}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('tftp', 'embed'))
    parser.add_argument('models', nargs='+')
    args = parser.parse_args()
    dest = EMBEDDED
    if args.action == 'tftp':
        root = os.environ.get('TFTP_DIR', '')
        if not root.strip():
            parser.error('Set TFTP_DIR to the folder served by your TFTP server.')
        dest = Path(root).expanduser()
    try:
        deploy(collect(args.models, embed=args.action == 'embed'), dest)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    if args.action == 'embed':
        print('Rebuild the FPGA application to include the new model files.')
