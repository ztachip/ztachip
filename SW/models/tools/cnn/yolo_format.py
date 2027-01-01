# SPDX-License-Identifier: Apache-2.0
"""YOLOv10n identity, head contract and read support for the original ZUF."""
from pathlib import Path
import struct
from cnn_format import CONV, OP, TENSOR, PARAM_START, SCHEMA, read_graph, write_graph, zuf

VERSION = 3  # Old packed Y10N.ZTA file and original yolo.schema only
HEADER = struct.Struct('<4s15I')
NOPS = 131
NTENSORS = NOPS + 1
NAME, COMPONENT = 'YOLOv10', 'detection'
SIZES = (256, 320, 640)


def check(side, heads, tensors, ops):
    if (side not in SIZES or len(heads) != 6 or len(ops) != NOPS or
            len(tensors) != NTENSORS or
            any(not 0 < h < NTENSORS or tuple(tensors[h][:2]) !=
                (side//(8 << (i//2)), 80 if i%2 else 64) for i, h in enumerate(heads))):
        raise ValueError('Expected the 131-operation YOLOv10n graph and six detection heads')


def write(path, side, workspace, heads, tensors, ops, parameters):
    check(side, heads, tensors, ops)
    write_graph(path, NAME, COMPONENT, side, workspace, heads, tensors, ops,
                parameters, metadata={'yolo.variant': 'n'})


def read(path):
    data, entries = zuf.read(path, NAME, COMPONENT)
    if zuf.string(data, entries, 'yolo.variant') != 'n':
        raise ValueError('Expected YOLOv10n')
    legacy = ('yolo.schema', VERSION, 'yolo.input_size', 'yolo.heads')
    side, heads, tensors, ops, params = read_graph(
        data, entries, legacy=legacy if 'yolo.schema' in entries else None)
    # Keep the adapter as strict as GraphNodeYolo::Configure. The shared
    # reader also knows the channel operators and packing in schema 2.
    if 'yolo.schema' not in entries and struct.unpack('<I', entries['cnn.schema'].payload(data))[0] != SCHEMA:
        raise ValueError('Expected YOLOv10n CNN schema 1')
    check(side, heads, tensors, ops)
    return side, tensors, ops, params


def upgrade(source, destination):
    """Translate an existing packed v3 file, without recalibrating or requantizing."""
    data = Path(source).read_bytes()
    if len(data) < HEADER.size:
        raise ValueError('Truncated Y10N header')
    magic, version, length, side, nt, no, workspace, *rest = HEADER.unpack_from(data)
    end = HEADER.size + nt*TENSOR.size + no*OP.size
    if ((magic, version, length, nt, no) != (b'Y10N', VERSION, len(data), NTENSORS, NOPS)
            or end > len(data)):
        raise ValueError('Expected Y10N.ZTA version 3')
    start = HEADER.size + nt*TENSOR.size
    tensors = list(TENSOR.iter_unpack(data[HEADER.size:start]))
    ops = [list(op) for op in OP.iter_unpack(data[start:end])]
    # Shift by complete pages. The old header and graph are replaced by
    # named records. Only the original packed constants and padding remain.
    first = min((v for op in ops if op[0] == CONV for v in op[10:]), default=length)
    if first < end or first >= length or first % 4096 != PARAM_START:
        raise ValueError('Unexpected Y10N v3 parameter layout')
    for op in ops:
        if op[0] == CONV:
            op[10:] = [v-first+PARAM_START for v in op[10:]]
    parameters = bytes(PARAM_START) + data[first:]
    write(destination, side, workspace, rest[:6], tensors, ops, parameters)


if __name__ == '__main__':
    import argparse
    p = argparse.ArgumentParser(description='Upgrade YOLOv10n Y10N.ZTA v3 to a named YOLOV10.ZUF')
    p.add_argument('source', type=Path)
    p.add_argument('destination', type=Path)
    args = p.parse_args()
    try:
        upgrade(args.source, args.destination)
        side, ts, ops, _ = read(args.destination)
        print(f'YOLOv10n {side}x{side}, {len(ts)} tensors, {len(ops)} operations')
    except (ValueError, OSError) as exc:
        p.error(str(exc))
