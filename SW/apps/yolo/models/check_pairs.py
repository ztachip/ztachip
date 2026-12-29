#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check a v1 or v2 source and its v3 image from the same calibration, including all padding."""
import argparse
from pathlib import Path
import numpy as np
from quant import pack
from yolo_format import HEADER, TENSOR, OP, CONV, VERSION


def check(original, candidate):
    """Invert the packed layout and compare every input byte including padding."""
    magic, version, length, side, nt, no = HEADER.unpack_from(original)[:6]
    if magic != b'Y10N' or version not in (1, 2) or length != len(original):
        raise ValueError('expected a Y10N v1 or v2 source')
    # Invert the new layout explicitly. Every byte including auxiliary tables
    # and inter-operator alignment must match the old image after inversion.
    restored = bytearray(candidate)
    if len(restored) != length or int.from_bytes(restored[4:8], 'little') != VERSION:
        raise ValueError('wrong version or size')
    restored[4:8] = original[4:8]
    checked = {1: 0, 3: 0}
    for i in range(no):
        op = OP.unpack_from(original, HEADER.size + nt*TENSOR.size + i*OP.size)
        k = op[6]
        if op[0] != CONV or k not in (1, 3) or op[8]:
            continue
        ci = TENSOR.unpack_from(original, HEADER.size + op[2]*TENSOR.size)[1]
        co = TENSOR.unpack_from(original, HEADER.size + op[1]*TENSOR.size)[1]
        pitch = (ci + 15) & ~15
        pos, n = op[10], k*k*pitch*co
        old = np.frombuffer(original, np.int8, n, pos).reshape(co//8, k*k, pitch, 8)
        new = np.frombuffer(candidate, np.int8, n, pos).reshape(co//8, k*k, pitch//2, 16)
        inverse = np.empty_like(old)
        inverse[:, :, 0::2] = new[:, :, :, 0::2]
        inverse[:, :, 1::2] = new[:, :, :, 1::2]
        if version == 2 and k == 3:
            if original[pos:pos+n] != candidate[pos:pos+n]:
                raise ValueError(f'operator {i}: v2 3x3 coefficients changed')
        elif not np.array_equal(inverse, old):
            raise ValueError(f'operator {i}: input pair or output lane mismatch')
        else:
            restored[pos:pos+n] = inverse.tobytes()
        # Replay the converter's direct OIHW input route with the same
        # quantized filters. Use synthetic scales for this layout check.
        w = inverse.transpose(0, 3, 2, 1).reshape(co, pitch, k, k)[:, :ci]
        direct = pack(w, np.zeros(co), .01, -128, .05, -128, False, True,
                      sw=np.ones(co)*.01, stride=op[7])[0]
        if direct.tobytes() != new.tobytes():
            raise ValueError(f'operator {i}: converter disagrees with repacker')
        checked[k] += 1
    if checked != {1: 41, 3: 28} or restored != original:
        raise ValueError('unexpected layer count or changes outside dense filters')
    print(f'{side}x{side} PASS  {sum(checked.values())} filters  {length} bytes restored exactly')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('original', type=Path)
    parser.add_argument('packed', type=Path)
    args = parser.parse_args()
    check(args.original.read_bytes(), args.packed.read_bytes())
