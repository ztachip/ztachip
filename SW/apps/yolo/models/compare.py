#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare the quantized PC graph with floating-point ONNX on identical images."""
import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

import numpy as np
import onnx
import onnxruntime as ort
from PIL import Image
from convert import network, HEADS
from yolo_format import read


def decode(outputs):
    """Use the same probability cutoff, 16-bin box distances and top four as C++."""
    candidates = []
    for boxes, classes in zip(outputs[::2], outputs[1::2]):
        n = boxes.shape[-1]
        for c, y, x in np.argwhere(classes[0] > np.log(1/3)):
            d = boxes[0, :, y, x].reshape(4, 16)
            p = np.exp(d - d.max(1, keepdims=True))
            left, top, right, bottom = p @ np.arange(16) / p.sum(1)
            edges = np.array([x+.5-left, y+.5-top, x+.5+right, y+.5+bottom])
            candidates.append((int(c), float(classes[0, c, y, x]), np.clip(edges/n, 0, 1)))
    return sorted(candidates, key=lambda b: -b[1])[:4]


def iou(a, b):
    """Compute intersection over union in normalized coordinates."""
    cross = np.minimum(a[2:], b[2:]) - np.maximum(a[:2], b[:2])
    inter = np.maximum(cross, 0).prod()
    union = (a[2:]-a[:2]).prod() + (b[2:]-b[:2]).prod() - inter
    return inter/union if union else 0.


def compare(args):
    """Give both backends identical pixels. Consume each reference match only once."""
    size = read(args.blob)[0]
    model = network(args.onnx, size)
    for i in HEADS:
        model.graph.output.append(onnx.helper.make_tensor_value_info(
            model.graph.node[i].output[0], onnx.TensorProto.FLOAT, [1, None, None, None]))
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    session = ort.InferenceSession(model.SerializeToString(), options,
                                   providers=['CPUExecutionProvider'])
    images = sorted(p for p in args.images.rglob('*')
                    if p.suffix.lower() in ('.jpg', '.jpeg', '.png', '.bmp'))[args.skip:]
    if not images:
        raise ValueError('no images selected')
    matches = []
    fp = quant = 0
    with TemporaryDirectory() as d:
        frame = Path(d)/'frame.bmp'
        for path in images:
            with Image.open(path) as src:
                img = src.convert('RGB').resize((size, size), Image.Resampling.BILINEAR)
            img.save(frame)
            x = np.asarray(img, np.float32).transpose(2, 0, 1)[None]/255.
            expected = decode(session.run(None, {'images': x}))
            fp += len(expected)
            lines = subprocess.check_output([str(args.check.resolve()), str(args.blob.resolve()),
                                             str(frame)], text=True).splitlines()
            first = next(i for i, line in enumerate(lines) if line.startswith('YOLOv10n '))
            found = lines[first+1:]
            assert len(found) == int(lines[first].split()[-2])
            quant += len(found)
            for line in found:
                parts = line.split()
                coords = np.array(parts[-4:], float)
                pairs = [(iou(b, coords), j) for j, (c, _, b) in enumerate(expected)
                         if c == int(parts[0])]
                score, j = max(pairs, default=(0, None))
                if score >= .5:
                    del expected[j]
                    matches.append(score)
    print(f'{len(images)} frames, FP32 {fp}, INT8 {quant}, matched {len(matches)} '
          f'at same class and IoU >= 0.5, mean matched IoU '
          f'{np.mean(matches) if matches else 0.:.4f}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('onnx', 'blob', 'check', 'images'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--skip', type=int, default=64, help='skip calibration images')
    compare(parser.parse_args())
