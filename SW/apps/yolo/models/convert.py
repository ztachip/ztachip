#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compile the pinned YOLOv10n one-to-one graph for ztachip Gen1."""
import argparse
from pathlib import Path
import hashlib

import numpy as np
import onnx
from onnx import numpy_helper as nh
import onnxruntime as ort
from PIL import Image
from quant import pack
from yolo_format import (write, PARAM_START, CONV, SLICE, CONCAT, ADD,
                         POOL, UP, ATTENTION, VALUE)

# This is a compiler for this export, not an arbitrary ONNX interpreter.
# Pin the graph so the fused attention block and head indices cannot drift.
SHA256 = "a77dd863933f184a19e84361c64b788228a7c7dacc2c78939239a96ad3efca3b"
HEADS = (214, 227, 235, 248, 256, 269)    # boxes then classes, stride 8/16/32


def network(path, size):
    """Check the pinned graph before pruning it and replacing fixed spatial shapes.

    Use the six one-to-one heads directly. Pruning the training and postprocessing
    branches removes work that the on-board top-four decoder would discard."""
    raw = path.read_bytes()
    if hashlib.sha256(raw).hexdigest() != SHA256:
        raise ValueError("Expected the pinned onnx-community/yolov10n export (see README)")
    model = onnx.load_from_string(raw)
    g = model.graph
    # Keep the box and class logits separate for each scale. Decode DFL and
    # select the highest scores on the CPU, without a second NMS pass.
    del g.node[271:]
    del g.value_info[:]
    del g.output[:]
    for axis in (2, 3):
        g.input[0].type.tensor_type.shape.dim[axis].dim_value = size
    grid = size // 32
    shapes = {g.node[106].input[1]: [1, 2, -1, grid*grid],
              g.node[114].input[1]: [1, -1, grid, grid]}
    used = {x for n in g.node for x in n.input}
    for t in list(g.initializer):
        if t.name in shapes:
            t.CopyFrom(nh.from_array(np.array(shapes[t.name], np.int64), t.name))
        elif t.name not in used:
            g.initializer.remove(t)
    return model


def plan(graph):
    """Yield (kind, output, inputs, node index, stride-independent argument)."""
    nodes = graph.node
    i = 0
    while i < len(nodes):
        n = nodes[i]
        if i == 106:
            # [N,2,32+32+64,H*W] Q,K,V. Keep the V branch for positional encoding.
            for op, index in ((ATTENTION, 114), (VALUE, 115)):
                yield op, nodes[index].output[0], [n.input[0]], index, 0
            i = 116
            continue
        if i in (228, 249, 270):
            i += 1
            continue
        if n.op_type == 'Conv':
            silu = nodes[i+1].op_type == 'Sigmoid'
            end = i + (2 if silu else 0)
            if silu and (nodes[end].op_type != 'Mul' or n.output[0] not in nodes[end].input):
                raise ValueError('unexpected SiLU')
            yield CONV, nodes[end].output[0], [n.input[0]], i, int(silu)
            i = end
        elif n.op_type == 'Split':
            for part, out in enumerate(n.output):
                yield SLICE, out, [n.input[0]], i, part
        else:
            kind = {'Resize': UP, 'Add': ADD, 'Concat': CONCAT, 'MaxPool': POOL}[n.op_type]
            yield kind, n.output[0], list(n.input[:1] if kind == UP else n.input), i, 0
        i += 1


def calibrate(model, names, images, size):
    """Collect min/max on fused outputs so every stored tensor has one INT8 scale.

    Include real zero in each range. The padding code must describe real zero
    even for activations that never go negative in the calibration set."""
    for name in names:
        model.graph.output.append(onnx.helper.make_tensor_value_info(
            name, onnx.TensorProto.FLOAT, [1, None, None, None]))
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    session = ort.InferenceSession(model.SerializeToString(), options,
                                   providers=['CPUExecutionProvider'])
    ranges = {}
    for path in images:
        with Image.open(path) as img:
            rgb = img.convert('RGB').resize((size, size), Image.Resampling.BILINEAR)
        x = np.asarray(rgb, np.float32).transpose(2, 0, 1)[None] / 255.
        for key, a in zip(names, session.run(None, {'images': x})):
            low, high = ranges.get(key, (0., 0.))
            ranges[key] = min(low, float(a.min())), max(high, float(a.max()))
    meta = {'images': [size, 3, 0, -128, 1/255.]}
    for o in session.get_outputs():
        _, c, h, w = o.shape
        assert h == w and isinstance(c, int)
        low, high = ranges[o.name]
        scale = max((high - low) / 255., 1.e-8)
        meta[o.name] = [h, c, 0, round(-low / scale)-128, scale]
    return meta


def align(x, boundary=64):
    """Round a byte position up to a power-of-two transfer boundary."""
    return (x + boundary - 1) & -boundary


def workspace(ts, ops, heads):
    """Place nonoverlapping lifetimes in the same arena to reduce peak activation RAM."""
    # First fit with lifetime reuse. Inputs stay live through the last
    # consuming operator, and all six raw detection heads survive decoding.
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


def compile_model(model, size, images):
    """Freeze all packing, offsets, activation tables and tensor lifetimes offline.

    Return arguments for yolo_format.write. A change to the field order must
    be coordinated with the C++ schema and the reference checker."""
    g = model.graph
    instructions = list(plan(g))
    names = [op[1] for op in instructions]
    params = {v.name: nh.to_array(v) for v in g.initializer}
    meta = calibrate(model, names, images, size)
    ts = list(meta.values())
    ids = {key: i for i, key in enumerate(meta)}
    heads = [ids[g.node[j].output[0]] for j in HEADS]
    payload = bytearray(PARAM_START)

    def store(data, boundary):
        """Align the parameter relative to its page-aligned record before appending."""
        pos = align(len(payload), boundary)
        payload.extend(bytes(pos-len(payload)))
        payload.extend(data.tobytes())
        return pos

    ops = []
    for kind, out, inputs, index, arg in instructions:
        n = g.node[index]
        src = [ids[x] for x in inputs]
        assert 1 <= len(src) <= 4
        # opcode, destination, inputs[4], kernel, stride, depthwise, argument, four offsets
        op = [kind, ids[out], *src, *([0xffffffff]*(4-len(src))), 0, 0, 0, arg, 0, 0, 0, 0]
        if kind == CONV:
            w, b = (params[x] for x in n.input[1:])
            a = {v.name: onnx.helper.get_attribute_value(v) for v in n.attribute}
            k, st, groups = w.shape[2], a['strides'][0], a['group']
            _, ci, _, zx, sx = meta[inputs[0]]
            _, co, _, zy, sy = meta[out]
            assert groups == 1 or groups == ci == co
            assert a['pads'] == [k//2]*4 and a['strides'] == [st]*2
            assert a['dilations'] == [1, 1] and w.shape == (co, ci//groups, k, k)
            op[6:9] = [k, st, int(groups > 1)]
            values = pack(w, b, sx, zx, sy, zy, groups > 1, bool(arg), stride=st)
            # Keep the 514-byte stream table together. A core group
            # loads up to 128 bytes of scale or bias on Gen1.
            op[13] = store(values[3], 1024)
            op[11] = store(values[1], 128)
            op[12] = store(values[2], 128)
            op[10] = store(values[0], 512)
        ops.append(op)
    arena = workspace(ts, ops, heads)
    print(f'{sum(x[0]==CONV for x in ops)} convolutions, {len(ops)} ops, '
          f'{len(payload)} parameter bytes, {arena} activation bytes')
    return size, arena, heads, ts, ops, payload


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('model', type=Path)
    p.add_argument('calibration', type=Path, help='directory of RGB images')
    p.add_argument('-o', '--output', type=Path, default=Path('Y10N.ZUF'))
    p.add_argument('--size', type=int, choices=(256, 320, 640), default=320)
    p.add_argument('--count', type=int, default=64)
    args = p.parse_args()
    images = sorted(f for f in args.calibration.rglob('*')
                    if f.suffix.lower() in ('.png', '.jpg', '.jpeg', '.bmp'))[:args.count]
    if not images or args.count < 1:
        p.error('provide at least one calibration image')
    print('Calibrating with', len(images), 'images at', args.size, flush=True)
    write(args.output, *compile_model(network(args.model, args.size), args.size, images))
