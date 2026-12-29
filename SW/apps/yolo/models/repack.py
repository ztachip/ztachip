#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Upgrade a released YOLOv10n v1 or v2 file to the v3 B0/B1 layout."""
from pathlib import Path
import argparse
import hashlib
import struct
import numpy as np
from quant import dense_pairs
from yolo_format import HEADER, TENSOR, OP, CONV, VERSION

V1 = {
    256: '1866cafd42a38fec3e1c7b3ead3a3a336df8bab36ee6e06fb634058a84b1a186',
    320: '3e97c44e5d0356e56f9f064538a3a7316931f5b99aafcc52c09fb9f79e267391',
    640: '8da3168a8c10e3d40c31d7feef760730d13ef662022c3d448b6fc38f08528bd9',
}
V2 = {
    256: '0c3c14e17ded090282c4d96ef4804eef323c019053aff127da7b92fa9626d3ab',
    320: '578331972b762a7fc48fd7c1141e094c5683a4c00353dd52218335ff8c871914',
    640: '559de23f525da504bb42ad6075a0c0119151097efc18a42843fef0f9bc5c9d35',
}


def repack(data):
    """Pair adjacent input channels in verified legacy exports without recalibration."""
    magic, version, length, side, nt, no = HEADER.unpack_from(data)[:6]
    allowed = {1: V1, 2: V2}.get(version, {})
    if (magic != b'Y10N' or length != len(data) or
            hashlib.sha256(data).hexdigest() != allowed.get(side)):
        raise ValueError('expected a released 256, 320 or 640 YOLOv10n v1 or v2 image')
    result = bytearray(data)
    count = {1: 0, 3: 0}
    for i in range(no):
        op = OP.unpack_from(data, HEADER.size + TENSOR.size*nt + OP.size*i)
        k = op[6]
        # The 3x3 coefficients in v2 are already paired.
        if op[0] != CONV or op[8] or (k != 1 and (k != 3 or version == 2)):
            continue
        ci = TENSOR.unpack_from(data, HEADER.size + TENSOR.size*op[2])[1]
        co = TENSOR.unpack_from(data, HEADER.size + TENSOR.size*op[1])[1]
        pitch = (ci+15) & ~15
        pos = op[10]
        raw = np.frombuffer(data, np.int8, k*k*pitch*co, pos).reshape(co//8, k*k, pitch, 8)
        packed = dense_pairs(raw, ci, op[7])
        result[pos:pos+raw.nbytes] = packed.tobytes()
        count[k] += 1
    if count != {1: 41, 3: 28 if version == 1 else 0}:
        raise ValueError('unexpected number of dense filters')
    struct.pack_into('<I', result, 4, VERSION)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    if args.destination.resolve() == args.source.resolve():
        parser.error('select a separate output file to preserve the original')
    blob = repack(args.source.read_bytes())
    args.destination.write_bytes(blob)
    print(args.destination, len(blob), hashlib.sha256(blob).hexdigest())
