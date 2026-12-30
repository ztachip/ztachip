#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Reproduce the YOLOv10n demo with verified ONNX and COCO128 inputs."""
import argparse
import hashlib
from pathlib import Path
import shutil
import tempfile
import urllib.request
import zipfile

from check_quant import tables
from convert import convert
from yolov10n import URL, SHA256
from yolo_format import SIZES

ROOT = Path(__file__).resolve().parents[4]
CACHE = ROOT / 'build' / 'onnx'
COCO_URL = 'https://github.com/ultralytics/assets/releases/download/v0.0.0/coco128.zip'
COCO_SHA256 = '61e5e3028863d8ffc3b81d6a514603954889f0edd5e4b44c4ce60b2da99aeb8e'


def fetch(name, url, digest):
    """Never pass a partial download or an unverified archive to the converter."""
    path = CACHE / name
    if path.exists():
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f'Wrong SHA-256 for {path}. Remove it to download again.')
        return path
    print('Downloading', name, flush=True)
    with tempfile.TemporaryDirectory(dir=CACHE) as tmp:
        part = Path(tmp)/name
        with urllib.request.urlopen(url, timeout=90) as src, part.open('wb') as dst:
            shutil.copyfileobj(src, dst)
        if hashlib.sha256(part.read_bytes()).hexdigest() != digest:
            raise ValueError(f'Wrong SHA-256 for downloaded {name}')
        part.replace(path)
    return path


def build(size, out_dir):
    CACHE.mkdir(parents=True, exist_ok=True)
    onnx = fetch('y10n.onnx', URL, SHA256)
    archive = fetch('coco128.zip', COCO_URL, COCO_SHA256)
    images = CACHE / 'coco128'
    images.mkdir(exist_ok=True)
    # Only use the 128 reference images. A stray image would change which
    # frames are used to calibrate the model and which are held out.
    with zipfile.ZipFile(archive) as z:
        paths = [p for p in z.namelist() if p.startswith('coco128/images/train2017/')
                 and p.endswith('.jpg')]
        if len(paths) != 128:
            raise ValueError('Expected 128 COCO images')
        for path in paths:
            (images / Path(path).name).write_bytes(z.read(path))
    if {p.name for p in images.iterdir()} != {Path(p).name for p in paths}:
        raise ValueError(f'Unexpected files in {images}. Use a clean cache.')

    # One YOLOV10.ZUF serves both targets. Stage it next to the final file
    # so only a verified detector replaces the previous one, even when
    # OUT_DIR is on a shared drive separate from the download cache.
    out_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out_dir) as tmp:
        packed = Path(tmp) / 'YOLOV10.ZUF'
        convert(onnx, images, packed, size, 64)
        tables(packed)
        packed.replace(out_dir / packed.name)
        print('Generated', out_dir / packed.name)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--size', type=int, choices=SIZES, default=320)
    parser.add_argument('--target', choices=('both', 'fpga', 'pc-sim'), default='both',
                        help='Accepted for compatibility. All targets share YOLOV10.ZUF.')
    parser.add_argument('--out-dir', type=Path, default=ROOT/'SW/models/yolov10/generated')
    args = parser.parse_args()
    try:
        build(args.size, args.out_dir)
    except (ValueError, OSError, zipfile.BadZipFile) as error:
        parser.error(str(error))
