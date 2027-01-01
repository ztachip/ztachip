#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Reproduce the YOLOv10n demo with verified ONNX and COCO128 inputs."""
import argparse
from pathlib import Path
import tempfile

from assets import ROOT, fetch, calibration_images
from check_quant import tables
from convert import convert
from yolov10n import URL, SHA256
from yolo_format import SIZES


def build(size, out_dir):
    images = calibration_images()
    onnx = fetch('y10n.onnx', URL, SHA256)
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
