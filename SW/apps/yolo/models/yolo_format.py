# SPDX-License-Identifier: Apache-2.0
"""YOLOv10n schema 3 records. The 64-byte header is used only for migration."""
import struct

VERSION = 3
CONV, SLICE, CONCAT, ADD, POOL, UP, ATTENTION, VALUE = range(1, 9)
HEADER = struct.Struct('<4s15I')
TENSOR = struct.Struct('<IIIif')
OP = struct.Struct('<14I')

# Share only ZUF serialization. This module owns the YOLO graph ABI and
# physical layout. The same records feed sim_pc and the four-core board.
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'zuf'))
import zuf

NOPS = 131
NTENSORS = NOPS + 1
# Reproduce the released v3 kernel addresses modulo 4096. In the legacy
# image the first SPU table started 2048 bytes into a page. Keeping this
# phase avoids shifting a previously aligned transfer across a page boundary.
PARAM_START = 2048


def write(path, side, workspace, heads, tensors, ops, parameters):
    """Serialize the graph once. The hardware never repacks coefficients."""
    if (side not in (256, 320, 640) or len(heads) != 6 or len(ops) != NOPS or
            len(tensors) != NTENSORS or any(not 0 <= i < NTENSORS for i in heads) or
            not 0 < workspace <= 16*1024*1024):
        raise ValueError('Expected the 131-operation YOLOv10n graph')
    validate_parameters(tensors, ops, parameters)
    with zuf.ZUF(path, 'YOLOv10', 'detection') as z:
        z.string('yolo.variant', 'n')
        z.u32('yolo.schema', VERSION)
        z.u32('yolo.input_size', side)
        z.ints('yolo.heads', heads)
        z.u32('graph.workspace', workspace)
        z.blob('graph.tensors', b''.join(TENSOR.pack(*row) for row in tensors))
        z.blob('graph.operations', b''.join(OP.pack(*row) for row in ops))
        # Kernel offsets are relative to this record, never to the file.
        # The payload starts on a page in both the file and the DDR buffer.
        z.blob('graph.parameters', parameters, alignment=4096)


def read(path):
    """Return the input side, tensor records, op records and one parameter view."""
    data, entries = zuf.read(path, 'YOLOv10', 'detection')

    def view(key, kind=zuf.U8, count=None):
        """Reject the wrong record type or count before interpreting its payload."""
        e = entries.get(key)
        if not e or e.kind != kind or (count is not None and e.count != count):
            raise ValueError('Invalid YOLO record: ' + key)
        return e.payload(data)

    side, = struct.unpack('<I', view('yolo.input_size', zuf.U32, 1))
    version, = struct.unpack('<I', view('yolo.schema', zuf.U32, 1))
    if (side not in (256, 320, 640) or version != VERSION or
            zuf.string(data, entries, 'yolo.variant') != 'n'):
        raise ValueError('Expected YOLOv10n schema 3')
    heads = struct.unpack('<6I', view('yolo.heads', zuf.U32, 6))
    size, = struct.unpack('<I', view('graph.workspace', zuf.U32, 1))
    if max(heads) >= NTENSORS or not 0 < size <= 16*1024*1024:
        raise ValueError('Invalid head index or workspace size')
    tensors = list(TENSOR.iter_unpack(view('graph.tensors', count=NTENSORS*TENSOR.size)))
    ops = list(OP.iter_unpack(view('graph.operations', count=NOPS*OP.size)))
    parameters = view('graph.parameters')
    if entries['graph.parameters'].offset % 4096:
        raise ValueError('Misaligned parameters')
    validate_parameters(tensors, ops, parameters)
    return side, tensors, ops, parameters


def validate_parameters(tensors, ops, parameters):
    """Check every parameter range before accepting a converted image."""
    for i, op in enumerate(ops):
        if op[1] != i+1 or op[2] > i or op[0] not in range(1, 9):
            raise ValueError(f'Invalid operation {i}')
        if op[0] == CONV:
            ci, co = tensors[op[2]][1], tensors[op[1]][1]
            pitch = 1 if op[8] else (ci+15)//16*16
            sizes = (co*op[6]**2*pitch, co*4, co*4, 514)
            for pos, size, align in zip(op[10:], sizes, (512,128,128,1024)):
                if pos < 0 or pos % align or pos+size > len(parameters):
                    raise ValueError(f'Invalid parameter range for operation {i}')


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
    p = argparse.ArgumentParser(description='Upgrade YOLOv10n Y10N.ZTA v3 to a named Y10N.ZUF')
    p.add_argument('source', type=Path)
    p.add_argument('destination', type=Path)
    args = p.parse_args()
    try:
        upgrade(args.source, args.destination)
        side, ts, ops, _ = read(args.destination)
        print(f'YOLOv10n {side}x{side}, {len(ts)} tensors, {len(ops)} operations')
    except (ValueError, OSError) as exc:
        p.error(str(exc))
