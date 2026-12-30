#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the packed SiLU tables."""
import argparse
from pathlib import Path
import numpy as np
from yolo_format import CONV, read


def tables(blob):
    """Check each discrete SPU input, including both sides of every segment boundary."""
    _, tensors, ops, data = read(blob)
    errors = []
    x = np.arange(-2048, 2048)
    seg = (x & 4095) >> 5
    for op in ops:
        if op[0] != CONV or not op[9]:
            continue
        _, _, _, z, s = tensors[op[1]]
        v = x * (max(8., (127-z)*s + .05) / 2047.)
        expected = np.clip(np.floor(v / (1 + np.exp(-v)) / s + .5) + z, -128, 127)
        table = np.frombuffer(data, '<i2', 257, op[13])
        result = table[2+2*seg] + ((table[1+2*seg]*(x & 31) + 16) >> 5)
        if result.min() < -128 or result.max() > 127:
            raise ValueError('SPU output outside INT8')
        errors.append(np.abs(expected-result))
    e = np.array(errors)
    print(f'{len(e)} SiLU tables, {e.size} codes, max error {e.max():g}, '
          f'mean absolute error {e.mean():.4f}, exact {np.mean(e==0):.2%}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('model', type=Path)
    tables(parser.parse_args().model)
