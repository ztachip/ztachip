# SPDX-License-Identifier: Apache-2.0
"""Shared CNN schema and lifetime planner. Keep in sync with cnn.h."""
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / 'tools' / 'zuf'))
import zuf

SCHEMA = 1
MAX_OPS = 188  # (4096 - 1088) / 16 bytes of per-op coefficients
CONV, SLICE, CONCAT, ADD, POOL, UP = range(1, 7)
# 7 and 8 are private to the released YOLO adapter. Never renumber them.
AVERAGE, GATE = 9, 10
EXTENDED = 2  # Packed 8-channel tails, vector weights, three RGB maps.
TENSOR = struct.Struct('<IIIif')
OP = struct.Struct('<14I')
# Preserve the alignment phase of the packed Gen1 filters in every ZUF.
PARAM_START = 2048


def align(x, boundary=64):
    """Round a byte position up to a power-of-two transfer boundary."""
    return (x + boundary - 1) & -boundary


def workspace(ts, ops, heads):
    """Place nonoverlapping lifetimes in the same arena to reduce peak activation RAM."""
    # First fit with lifetime reuse. Inputs stay live through the last
    # consuming operator, and all declared outputs survive until the model adapter reads them.
    last = list(range(len(ts)))
    for i, op in enumerate(ops, 1):
        for src in op[2:6]:
            if src != 0xffffffff:
                last[src] = i
    for t in heads:
        last[t] = len(ts)
    high = 0
    active = []
    for i, t in enumerate(ts):
        active = [(a, b, until) for a, b, until in active if until >= i]
        length = align(t[0]*t[0]*t[1])
        # Tile starts on powers of two keep small tensors within one AXI
        # page and start larger feature maps at a 4 KiB boundary.
        boundary = min(4096, 1 << (length-1).bit_length())
        offset = 0
        for start, end, _ in sorted(active):
            if offset + length <= start:
                break
            offset = max(offset, align(end, boundary))
        t[2] = offset
        active.append((offset, offset+length, last[i]))
        high = max(high, offset+length)
    return high


def write_graph(path, name, component, side, workspace, outputs, tensors, ops,
                parameters, *, metadata=None, labels=None, schema=SCHEMA):
    """The adapter owns its identity and extra strings. Graph offsets are
    relative to the activation arena or the aligned, read-only parameter blob."""
    if (not 0 < side <= 640 or side % 16 or not 0 < len(ops) <= MAX_OPS or
            len(tensors) != len(ops)+1 or not outputs or
            len(set(outputs)) != len(outputs) or
            any(not 0 < i < len(tensors) for i in outputs) or
            not 0 < workspace <= 16*1024*1024 or workspace % 64):
        raise ValueError('Invalid CNN dimensions, outputs or workspace')
    if labels is not None and any(not s or '\0' in s for s in labels):
        raise ValueError('Invalid classification label')
    validate_parameters(tensors, ops, parameters, schema, outputs)
    with zuf.ZUF(path, name, component) as z:
        z.u32('cnn.schema', schema)
        if labels is not None:
            # A byte-counted record lets the reader bound every string scan.
            z.blob('classification.labels', b''.join(s.encode() + b'\0' for s in labels))
        for key, value in (metadata or {}).items():
            z.string(key, value)
        z.u32('cnn.input_size', side)
        z.ints('cnn.outputs', outputs)
        z.u32('graph.workspace', workspace)
        z.blob('graph.tensors', b''.join(TENSOR.pack(*row) for row in tensors))
        z.blob('graph.operations', b''.join(OP.pack(*row) for row in ops))
        z.blob('graph.parameters', parameters, alignment=4096)


def read_graph(data, entries, *, legacy=None):
    """Read generic records or an adapter's explicitly named older layout."""
    def view(key, kind=zuf.U8, count=None):
        e = entries.get(key)
        if not e or e.kind != kind or (count is not None and e.count != count):
            raise ValueError('Invalid CNN record: ' + key)
        return e.payload(data)

    schema, expected, side_key, output_key = legacy or (
        'cnn.schema', SCHEMA, 'cnn.input_size', 'cnn.outputs')
    version, = struct.unpack('<I', view(schema, zuf.U32, 1))
    if version != expected and (legacy or version != EXTENDED):
        raise ValueError('Unsupported CNN graph version')
    side, = struct.unpack('<I', view(side_key, zuf.U32, 1))
    size, = struct.unpack('<I', view('graph.workspace', zuf.U32, 1))
    raw = view('graph.operations')
    if len(raw) % OP.size or not 0 < len(raw) <= MAX_OPS*OP.size:
        raise ValueError('Invalid CNN operation count')
    ops = list(OP.iter_unpack(raw))
    tensors = list(TENSOR.iter_unpack(view('graph.tensors', count=(len(ops)+1)*TENSOR.size)))
    outputs = [i for i, in struct.iter_unpack('<I', view(output_key, zuf.U32))]
    if (not 0 < side <= 640 or side % 16 or not 0 < size <= 16*1024*1024 or size % 64 or
            not outputs or len(set(outputs)) != len(outputs) or
            any(not 0 < i < len(tensors) for i in outputs)):
        raise ValueError('Invalid CNN dimensions, outputs or workspace')
    parameters = view('graph.parameters')
    if entries['graph.parameters'].offset % 4096:
        raise ValueError('Misaligned parameters')
    validate_parameters(tensors, ops, parameters, version, outputs)
    return side, outputs, tensors, ops, parameters


def validate_parameters(tensors, ops, parameters, schema, outputs):
    """Check every parameter range before accepting a converted image."""
    extended = schema == EXTENDED
    if extended and (len(parameters) < PARAM_START or struct.unpack_from('<H', parameters)[0] != 3):
        raise ValueError('Expected three aligned input maps')
    for i, op in enumerate(ops):
        if op[1] != i+1 or op[2] > i or not op[0]:
            raise ValueError(f'Invalid operation {i}')
        if op[0] in (AVERAGE, GATE) and not extended:
            raise ValueError('Channel operations require schema 2')
        if op[0] == CONV:
            if op[9] > (4 if extended else 1):
                raise ValueError('Unknown convolution activation')
            ci, co = tensors[op[2]][1], tensors[op[1]][1]
            pitch = 1 if op[8] else (ci+15)//16*16
            sizes = (co*op[6]**2*pitch, co*4, co*4, 514)
            for pos, size, align in zip(op[10:], sizes, (512,128,128,1024)):
                if pos < 0 or pos % align or pos+size > len(parameters):
                    raise ValueError(f'Invalid parameter range for operation {i}')
            maps, = struct.unpack_from('<H', parameters, op[13])
            if maps != 1:
                # A scaled stem has no scalar interpretation at a second
                # consumer. The private DW edge must be the only way out.
                if not (extended and i == 0 and maps == 4 and ci == 3 and co == 16 and
                        tuple(op[6:9]) == (3,2,0) and op[13]%4096 == 0 and
                        op[13]+2050 <= len(parameters) and len(ops)>1 and
                        ops[1][0] == CONV and ops[1][8] == 1 and ops[1][2] == 1 and
                        1 not in outputs and all(1 not in row[2:6] for row in ops[2:])):
                    raise ValueError('Invalid multi-map activation')
