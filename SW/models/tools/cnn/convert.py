#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build a YOLOv10n CNN ZUF from the pinned ONNX export and RGB calibration images."""
import argparse
from pathlib import Path
from yolov10n import compile_onnx
from yolo_format import SIZES, write


def convert(model, calibration, output, size, count):
    images = sorted(f for f in calibration.rglob('*') if f.is_file() and
                    f.suffix.lower() in ('.png', '.jpg', '.jpeg', '.bmp'))[:count]
    if not images or count < 1:
        raise ValueError('provide at least one calibration image')
    if output.exists():
        raise ValueError(f'{output} already exists. Choose a fresh output path.')
    print('Calibrating with', len(images), 'images at', size, flush=True)
    write(output, *compile_onnx(model, size, images))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('model', type=Path)
    p.add_argument('calibration', type=Path, help='directory of RGB images')
    p.add_argument('-o', '--output', type=Path, default=Path('YOLOV10.ZUF'))
    p.add_argument('--size', type=int, choices=SIZES, default=320)
    p.add_argument('--count', type=int, default=64)
    args = p.parse_args()
    try:
        convert(args.model, args.calibration, args.output, args.size, args.count)
    except (OSError, ValueError) as error:
        p.error(str(error))
