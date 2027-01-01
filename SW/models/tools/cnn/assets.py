# SPDX-License-Identifier: Apache-2.0
"""Pinned file cache and calibration images shared by all CNN adapters."""
import hashlib
from pathlib import Path
import shutil
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[4]
CACHE = ROOT / 'build' / 'onnx'
COCO_URL = 'https://github.com/ultralytics/assets/releases/download/v0.0.0/coco128.zip'
COCO_SHA256 = '61e5e3028863d8ffc3b81d6a514603954889f0edd5e4b44c4ce60b2da99aeb8e'


def fetch(name, url, digest):
    """Never pass a partial download or an unverified archive to the converter."""
    CACHE.mkdir(parents=True, exist_ok=True)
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


def calibration_images():
    """Share the verified image split. Never fetch detector weights for other models."""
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

    return images
