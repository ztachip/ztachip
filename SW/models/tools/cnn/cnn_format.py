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
                parameters, *, metadata=None):
    """The adapter owns its identity and extra strings. Graph offsets are
    relative to the activation arena or the aligned, read-only parameter blob."""
    if (not 0 < side <= 640 or side % 16 or not 0 < len(ops) <= MAX_OPS or
            len(tensors) != len(ops)+1 or not outputs or
            len(set(outputs)) != len(outputs) or
            any(not 0 < i < len(tensors) for i in outputs) or
            not 0 < workspace <= 16*1024*1024 or workspace % 64):
        raise ValueError('Invalid CNN dimensions, outputs or workspace')
    validate_parameters(tensors, ops, parameters)
    with zuf.ZUF(path, name, component) as z:
        z.u32('cnn.schema', SCHEMA)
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
    if struct.unpack('<I', view(schema, zuf.U32, 1))[0] != expected:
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
    validate_parameters(tensors, ops, parameters)
    return side, outputs, tensors, ops, parameters


def validate_parameters(tensors, ops, parameters):
    """Check every parameter range before accepting a converted image."""
    for i, op in enumerate(ops):
        if op[1] != i+1 or op[2] > i or not op[0]:
            raise ValueError(f'Invalid operation {i}')
        if op[0] == CONV:
            ci, co = tensors[op[2]][1], tensors[op[1]][1]
            pitch = 1 if op[8] else (ci+15)//16*16
            sizes = (co*op[6]**2*pitch, co*4, co*4, 514)
            for pos, size, align in zip(op[10:], sizes, (512,128,128,1024)):
                if pos < 0 or pos % align or pos+size > len(parameters):
                    raise ValueError(f'Invalid parameter range for operation {i}')
